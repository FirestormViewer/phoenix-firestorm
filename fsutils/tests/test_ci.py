"""Regression checks for the CI deployment boundary and result reporting."""
import argparse
from contextlib import redirect_stdout
import io
import importlib.util
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import MagicMock, call, patch
from urllib.error import HTTPError

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'fsutils'))
import ci

spec = importlib.util.spec_from_file_location('fs_viewer_manifest', ROOT / 'indra/newview/fs_viewer_manifest.py')
manifest_module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(manifest_module)


class Workspace(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        old = Path.cwd()
        self.addCleanup(os.chdir, old)
        os.chdir(self.tmp.name)
        self.env = patch.dict(os.environ, {
            'PATH': os.environ.get('PATH', ''), 'GITHUB_REPOSITORY': 'example/viewer',
            'GITHUB_SHA': 'abc123', 'GITHUB_RUN_ID': '42', 'GITHUB_RUN_ATTEMPT': '2',
            'GITHUB_OUTPUT': str(Path('outputs').resolve()),
            'GITHUB_STEP_SUMMARY': str(Path('summary').resolve()),
        }, clear=True)
        self.env.start()
        self.addCleanup(self.env.stop)

    def fixture(self, cells=None):
        cells = ci.matrix() if cells is None else cells
        plan = dict(ci.identity(), release_type='Nightly', version='7.3.0', build='123', cells=cells)
        records, jobs, artifacts = [], [], []
        for index, cell in enumerate(cells, start=1):
            records.append(dict(ci.identity(), cell=cell,
                                steps=dict.fromkeys(ci.REQUIRED_STEPS, 'success'), artifact_id=str(index),
                                tests={'state': 'passed', 'total': 5, 'passed': 5, 'failed': 0, 'skipped': 0},
                                deliverables=[{'name': 'Phoenix-test.dmg', 'size': 5, 'sha256': 'unused'}]))
            if cell['os'].startswith('macos'):
                records[-1]['deliverables'][0]['signature_verified'] = True
            jobs.append({'id': index, 'name': 'Build / ' + ci.cell_key(cell), 'conclusion': 'success',
                         'run_attempt': int(plan['attempt']), 'started_at': '2026-01-01T10:00:00Z',
                         'completed_at': '2026-01-01T10:30:00Z',
                         'html_url': 'https://github.com/example/job', 'steps': []})
            artifacts.append({'id': index, 'name': ci.artifact_name('Nightly', cell),
                              'expired': False, 'size_in_bytes': 100})
        return plan, records, jobs, artifacts



class CIWorkflow(Workspace):
    def test_policy_and_matrix(self):
        self.assertEqual(ci.release_type('workflow_dispatch', 'Firestorm7.3.0'), 'Manual')
        self.assertEqual(ci.release_type('workflow_dispatch', 'main', True), 'Profiling')
        self.assertEqual(ci.release_type('schedule', 'Firestorm7.3.0'), 'Nightly')
        for branch, expected in [('Firestorm7.3.0', 'Release'), ('7.3preview', 'Beta'),
                                 ('7.3alpha', 'Alpha'), ('7.3nightly', 'Nightly')]:
            self.assertEqual(ci.release_type('push', branch), expected)
        with self.assertRaises(ValueError):
            ci.release_type('push', 'unknown')
        self.assertEqual(len(ci.matrix()), 12)
        self.assertEqual(len(ci.matrix(True)), 1)
        for channel in ('Manual', 'Profiling'):
            self.assertEqual(ci.CHANNELS[channel], ('test', 'MANUAL_WEBHOOK_URL'))

    def test_complete_matrix_passes(self):
        gate = ci.check_results(*self.fixture(), 'success')
        self.assertTrue(gate['passed'])
        self.assertEqual(len(gate['results']), 12)

    def test_abandoned_nightly_deploys_eight_and_retries_only_unassigned_jobs(self):
        with patch.dict(os.environ, GITHUB_RUN_ATTEMPT='1', CI_MATRIX_RESULT='abandoned', CI_DEPLOY='True'):
            plan, records, jobs, artifacts = self.fixture()
            for job in jobs[:2]:
                job.update(conclusion='cancelled', steps=[], runner_id=0, runner_name='')
            for job in jobs[2:4]:
                job.update(conclusion='failure', steps=[{'name': 'build', 'conclusion': 'failure'}])
            for record in records[2:4]:
                record['steps']['build'] = 'failure'
            ci.write_json('ci-plan.json', plan)
            for index, record in enumerate(records[2:], start=2):
                ci.write_json(Path('ci-reports') / str(index) / 'result.json', record)
            with redirect_stdout(io.StringIO()), patch.object(ci, 'send_report') as report, \
                    patch.object(ci, 'pages', side_effect=[jobs, artifacts]), patch.object(ci, 'github') as api:
                ci.collect(None)
            report.assert_not_called()
            api.assert_not_called()
        gate = ci.read_json('ci-gate.json')
        self.assertFalse(gate['passed'])
        self.assertEqual(len(gate['results']), 12)
        self.assertEqual([row['artifact']['id'] for row in ci.deployment_rows(gate)], list(range(5, 13)))
        self.assertEqual(gate['retry_cells'], plan['cells'][:2])
        output = dict(line.split('=', 1) for line in Path('outputs').read_text().splitlines())
        self.assertEqual(output['artifact_ids'], ','.join(map(str, range(5, 13))))
        self.assertEqual(json.loads(output['retry_matrix']), {'include': plan['cells'][:2]})
        self.assertIn('PARTIAL DEPLOYMENT ALLOWED FOR 8 VERIFIED BUILDS', ci.report_text(gate))
        self.assertIn('CI failed', ci.report_text(gate))
        with patch.dict(os.environ, FS_BUILD_WEBHOOK_URL='https://discord.invalid/test'), \
                patch.object(ci, 'request_json') as send:
            ci.notify(argparse.Namespace(gate='ci-gate.json'))
        self.assertIn('UPLOADED 8 VERIFIED BUILDS', send.call_args.kwargs['payload']['content'])

    def test_strict_channels_and_invalid_aggregates_block_partial_deployment(self):
        plan, records, jobs, artifacts = self.fixture()
        jobs[0]['conclusion'] = 'failure'
        for channel in ('Release', 'Beta', 'Alpha', 'Manual', 'Profiling'):
            with self.subTest(channel=channel):
                plan['release_type'] = channel
                for artifact, cell in zip(artifacts, plan['cells']):
                    artifact['name'] = ci.artifact_name(channel, cell)
                gate = ci.check_results(plan, records, jobs, artifacts, 'failure')
                self.assertTrue(any(row['state'] == 'passed' for row in gate['results']))
                self.assertFalse(ci.deployment_rows(gate))
        plan['release_type'] = 'Nightly'
        for artifact, cell in zip(artifacts, plan['cells']):
            artifact['name'] = ci.artifact_name('Nightly', cell)
        self.assertFalse(ci.deployment_rows(ci.check_results(plan, records, jobs, artifacts, 'unknown')))
        jobs[0]['conclusion'] = 'success'
        self.assertFalse(ci.deployment_rows(ci.check_results(plan, records, jobs, artifacts, 'abandoned')))

    def test_runner_failure_requires_infrastructure_evidence(self):
        annotation = {'annotation_level': 'failure',
                      'message': 'The job was not acquired by Runner of type hosted even after multiple attempts.'}
        job = {'id': 10, 'conclusion': 'cancelled', 'runner_id': 0, 'runner_name': '', 'steps': []}
        with patch.object(ci, 'github', return_value=[]):
            self.assertFalse(ci.runner_failure(job, 'cancelled', False))
            self.assertFalse(ci.runner_failure(dict(job, runner_id=22), 'abandoned', False))
            self.assertFalse(ci.runner_failure(job, 'abandoned', True))
            self.assertFalse(ci.runner_failure(dict(job, conclusion='timed_out'), 'failure', False))
            missing_runner = dict(id=10, conclusion='failure', steps=[])
            self.assertFalse(ci.runner_failure(missing_runner, 'abandoned', False))
        with patch.object(ci, 'github', return_value=[annotation]) as api:
            self.assertTrue(ci.runner_failure(job, 'cancelled', False))
            api.assert_called_once_with('check-runs/10/annotations?per_page=100')
        with patch.object(ci, 'github', return_value=[annotation]) as api:
            for name in ('Configure', 'build', 'Build and run automated tests'):
                with self.subTest(name=name):
                    failed = dict(job, conclusion='failure', steps=[{'name': name, 'conclusion': 'failure'}])
                    self.assertFalse(ci.runner_failure(failed, 'abandoned', True))
            api.assert_not_called()
        for message in (
                'The hosted runner encountered an error while running your job. (Error Type: Disconnect)',
                'The hosted runner: GitHub Actions 339 lost communication with the server.'):
            with self.subTest(message=message), patch.object(
                    ci, 'github', return_value=[dict(annotation, message=message)]):
                self.assertTrue(ci.runner_failure(dict(job, runner_id=22), 'failure', False))
        with patch.object(ci, 'github', side_effect=ValueError('API unavailable')), redirect_stdout(io.StringIO()):
            self.assertFalse(ci.runner_failure(job, 'cancelled', False))

    def test_empty_nightly_still_requests_retry_without_deployment(self):
        with patch.dict(os.environ, GITHUB_RUN_ATTEMPT='1', CI_MATRIX_RESULT='abandoned', CI_DEPLOY='true'):
            plan, _, jobs, _ = self.fixture(ci.matrix(mac_only=True))
            ci.write_json('ci-plan.json', plan)
            jobs[0].update(conclusion='cancelled', steps=None, runner_id=0, runner_name='')
            with redirect_stdout(io.StringIO()), patch.object(ci, 'send_report', side_effect=ValueError), \
                    patch.object(ci, 'pages', side_effect=[jobs, []]):
                with self.assertRaisesRegex(ValueError, 'deployment is blocked'):
                    ci.collect(None)
        gate = ci.read_json('ci-gate.json')
        self.assertFalse(ci.deployment_rows(gate))
        self.assertEqual(gate['retry_cells'], plan['cells'])
        self.assertEqual(Path('outputs').read_text(), 'retry_matrix=' + json.dumps(
            {'include': plan['cells']}, separators=(',', ':')) + '\n')

    def test_retry_verifies_only_selected_retry_jobs(self):
        version = Path('indra/newview/VIEWER_VERSION_FS.txt')
        version.parent.mkdir(parents=True)
        version.write_text('7.3.0')
        cells = ci.matrix()[:2]
        os.environ.update(GITHUB_EVENT_NAME='schedule', GITHUB_REF_NAME='master',
                          CI_RETRY_MATRIX=json.dumps({'include': cells}), GITHUB_RUN_ATTEMPT='1')
        with patch.object(ci.subprocess, 'check_output', return_value='123'):
            ci.prepare(argparse.Namespace(mac_only=False))
        plan = ci.read_json('ci-plan.json')
        self.assertEqual(plan['cells'], cells)
        self.assertTrue(plan['retry'])
        _, records, jobs, artifacts = self.fixture(cells)
        retry_jobs = [dict(job, name=job['name'].replace('Build / ', 'Retry / ')) for job in jobs]
        retry_jobs[0].update(conclusion='cancelled', runner_id=0, steps=[])
        gate = ci.check_results(plan, records[1:], jobs + retry_jobs, artifacts, 'abandoned')
        self.assertEqual([row['artifact']['id'] for row in ci.deployment_rows(gate)], [2])
        self.assertFalse(ci.retry_cells(gate, jobs + retry_jobs))
        self.assertIn('CI retry failed', ci.report_text(gate))

    def test_retry_prepare_rejects_invalid_selections_and_non_nightly(self):
        version = Path('indra/newview/VIEWER_VERSION_FS.txt')
        version.parent.mkdir(parents=True)
        version.write_text('7.3.0')
        cell = ci.matrix()[0]
        for event, candidate in (
                ('schedule', []), ('schedule', [cell, cell]), ('schedule', [dict(cell, os='unknown')]),
                ('workflow_dispatch', [cell])):
            with self.subTest(event=event, candidate=candidate), patch.dict(
                    os.environ, GITHUB_EVENT_NAME=event, GITHUB_REF_NAME='master',
                    CI_RETRY_MATRIX=json.dumps({'include': candidate})):
                with self.assertRaisesRegex(ValueError, 'Invalid Nightly retry matrix'):
                    ci.prepare(argparse.Namespace(mac_only=False))

    def test_collect_accepts_successes_from_three_attempts(self):
        plan, records, jobs, artifacts = self.fixture()
        plan['attempt'] = '3'
        job_history = []
        # Carried-over successes get new job IDs but keep their original execution timestamps.
        successful_attempts = [1, 3, 2, 3] + [1] * 8
        for attempt, job, record in zip(successful_attempts, jobs, records):
            record['attempt'] = str(attempt)
            for job_attempt in (3, 1, 2):
                completed = job_attempt >= attempt
                job_history.append(dict(
                    job, id=job['id'] + len(jobs) * (job_attempt - 1), run_attempt=job_attempt,
                    conclusion='success' if completed else 'cancelled',
                    started_at=f'2026-01-0{attempt}T10:00:00Z' if completed else None,
                    completed_at=f'2026-01-0{attempt}T10:30:00Z' if completed else None))
        ci.write_json('ci-plan.json', plan)
        for record in records:
            cell = ci.cell_key(record['cell']).replace('/', '-')
            result_dir = Path('ci-reports') / f"ci-result-{cell}-{record['attempt']}"
            ci.write_json(result_dir / 'result.json', record)
        os.environ.update(CI_MATRIX_RESULT='success', GITHUB_RUN_ATTEMPT='3')
        with redirect_stdout(io.StringIO()), patch.object(ci, 'send_report'), \
                patch.object(ci, 'github', side_effect=[
                    {'jobs': job_history}, {'artifacts': artifacts}]) as github:
            ci.collect(None)
        self.assertEqual(github.call_args_list, [
            call('actions/runs/42/jobs?filter=all&per_page=100&page=1'),
            call('actions/runs/42/artifacts?per_page=100&page=1'),
        ])
        gate = ci.read_json('ci-gate.json')
        self.assertTrue(gate['passed'])
        self.assertEqual(gate['attempt'], '3')
        self.assertEqual([row['artifact']['id'] for row in gate['results']],
                         [artifact['id'] for artifact in artifacts])
        ids = ','.join(str(artifact['id']) for artifact in artifacts)
        self.assertEqual(Path(os.environ['GITHUB_OUTPUT']).read_text(), f'artifact_ids={ids}\n')

    def test_mac_only_gate_retry_with_no_build_retry(self):
        plan, records, jobs, artifacts = self.fixture(ci.matrix(mac_only=True))
        plan['attempt'] = '3'
        carried_job = dict(jobs[0], id=2, run_attempt=3)
        gate = ci.check_results(plan, records, [carried_job, *jobs], artifacts, 'success')
        self.assertTrue(gate['passed'])
        self.assertEqual(gate['attempt'], '3')
        self.assertEqual(gate['results'][0]['artifact']['id'], artifacts[0]['id'])

    def test_latest_job_cannot_fall_back_to_an_older_result(self):
        plan, records, jobs, artifacts = self.fixture(ci.matrix(mac_only=True))
        plan['attempt'] = '10'
        records[0]['attempt'] = '9'
        jobs[0]['run_attempt'] = 9
        for conclusion, state in (('success', 'failed'), ('failure', 'failed'), ('cancelled', 'cancelled')):
            with self.subTest(conclusion=conclusion):
                latest = dict(jobs[0], id=2, run_attempt=10, conclusion=conclusion,
                              started_at='2026-01-02T10:00:00Z', completed_at='2026-01-02T10:30:00Z')
                gate = ci.check_results(plan, records, [latest, *jobs], artifacts, 'success')
                self.assertFalse(gate['passed'])
                row = gate['results'][0]
                self.assertEqual(row['state'], state)
                self.assertFalse(row['artifact'])
                if conclusion == 'success':
                    self.assertIn('Missing CI result for attempt 10', row['detail'])

    def test_missing_timestamps_cannot_prove_job_was_carried_over(self):
        for field in ('started_at', 'completed_at'):
            with self.subTest(field=field):
                plan, records, jobs, artifacts = self.fixture(ci.matrix(mac_only=True))
                plan['attempt'] = '3'
                jobs[0][field] = None
                latest = dict(jobs[0], id=2, run_attempt=3)
                gate = ci.check_results(plan, records, [latest, *jobs], artifacts, 'success')
                self.assertFalse(gate['passed'])

    def test_failure_cancellation_timeout_and_missing_job_block(self):
        for conclusion in ('failure', 'cancelled', 'timed_out', None):
            with self.subTest(conclusion=conclusion):
                plan, records, jobs, artifacts = self.fixture()
                jobs[0]['conclusion'] = conclusion
                jobs[0]['steps'] = [{'name': 'Build/package', 'conclusion': 'failure'}]
                gate = ci.check_results(plan, records, jobs, artifacts, 'failure')
                self.assertFalse(gate['passed'])
                self.assertIn('Build/package', ci.report_text(gate))
        plan, records, jobs, artifacts = self.fixture()
        self.assertFalse(ci.check_results(plan, records, jobs[1:], artifacts, 'success')['passed'])

    def test_missing_failed_empty_or_skipped_test_results_block(self):
        for change in ('missing', 'failed', 'empty', 'all-skipped', 'compilation'):
            with self.subTest(change=change):
                plan, records, jobs, artifacts = self.fixture()
                if change == 'missing':
                    records.pop(0)
                elif change == 'failed':
                    records[0]['tests'].update(state='failed', failed=1)
                elif change == 'empty':
                    records[0]['tests'].update(total=0, passed=0)
                elif change == 'all-skipped':
                    records[0]['tests'].update(passed=0, skipped=5)
                else:
                    records[0]['steps']['build'] = 'failure'
                self.assertFalse(ci.check_results(plan, records, jobs, artifacts, 'success')['passed'])

    def test_missing_wrong_or_expired_artifacts_block(self):
        for change in ('missing', 'expired', 'wrong-name', 'empty', 'no-deliverable'):
            with self.subTest(change=change):
                plan, records, jobs, artifacts = self.fixture()
                if change == 'missing':
                    artifacts.pop(0)
                elif change == 'expired':
                    artifacts[0]['expired'] = True
                elif change == 'wrong-name':
                    artifacts[0]['name'] = 'symbols-only'
                elif change == 'empty':
                    artifacts[0]['size_in_bytes'] = 0
                else:
                    records[0]['deliverables'] = []
                self.assertFalse(ci.check_results(plan, records, jobs, artifacts, 'success')['passed'])

    def test_stale_and_duplicate_results_rejected(self):
        for field in ('sha', 'attempt', 'run_id', 'repository'):
            plan, records, jobs, artifacts = self.fixture()
            records[0][field] = 'wrong'
            with self.subTest(field=field), self.assertRaises(ValueError):
                ci.check_results(plan, records, jobs, artifacts, 'success')
        plan, records, jobs, artifacts = self.fixture()
        with self.assertRaises(ValueError):
            ci.check_results(plan, records + records[:1], jobs, artifacts, 'success')
        self.assertFalse(ci.check_results(*self.fixture(), 'failure')['passed'])

    def test_invalid_or_future_report_attempt_rejected(self):
        for attempt in ('0', '-1', '3', 1.5, True, None):
            with self.subTest(attempt=attempt):
                plan, records, jobs, artifacts = self.fixture()
                records[0]['attempt'] = attempt
                with self.assertRaises(ValueError):
                    ci.check_results(plan, records, jobs, artifacts, 'success')

    def test_invalid_future_or_duplicate_job_attempt_rejected(self):
        plan, records, jobs, artifacts = self.fixture(ci.matrix(mac_only=True))
        for attempt in (None, 0, 3):
            with self.subTest(attempt=attempt), self.assertRaises(ValueError):
                ci.check_results(plan, records, [dict(jobs[0], run_attempt=attempt)], artifacts, 'success')
        with self.assertRaises(ValueError):
            ci.check_results(plan, records, jobs + jobs, artifacts, 'success')

    def test_missing_current_job_blocks_gate(self):
        plan, records, jobs, artifacts = self.fixture(ci.matrix(mac_only=True))
        plan['attempt'] = '3'
        for include_current_result in (False, True):
            with self.subTest(include_current_result=include_current_result):
                available = records + [dict(records[0], attempt='3')] if include_current_result else records
                gate = ci.check_results(plan, available, jobs, artifacts, 'success')
                self.assertFalse(gate['passed'])

    def test_junit_totals_and_failures(self):
        Path('junit.xml').write_text('<testsuite><testcase name="pass"/>'
                                    '<testcase name="fail"><failure/></testcase>'
                                    '<testcase name="skip"><skipped/></testcase></testsuite>')
        self.assertEqual(ci.junit_summary('junit.xml'), {
            'total': 3, 'passed': 1, 'failed': 1, 'skipped': 1, 'failures': ['fail']})
        for xml in ('<testsuite/>', '<testsuite><testcase><skipped/></testcase></testsuite>'):
            Path('junit.xml').write_text(xml)
            with self.assertRaises(ValueError):
                ci.junit_summary('junit.xml')

    def test_discord_report_is_bounded_routed_and_has_no_mentions(self):
        for result in ('success', 'failure'):
            gate = ci.check_results(*self.fixture(), result)
            for channel, (_, secret) in ci.CHANNELS.items():
                with self.subTest(result=result, channel=channel):
                    gate['release_type'] = channel
                    os.environ[secret] = 'https://discord.invalid/test'
                    with patch.object(ci, 'request_json') as send:
                        ci.send_report(gate)
                        self.assertEqual(send.call_args.args[0], os.environ[secret])
                        payload = send.call_args.kwargs['payload']
                        self.assertLessEqual(len(payload['content']), 2000)
                        self.assertEqual(payload['allowed_mentions'], {'parse': []})
                        expected = 'DEPLOYMENT ALLOWED' if result == 'success' else 'DEPLOYMENT BLOCKED'
                        self.assertIn(expected, payload['content'])
                        self.assertIn('/actions/runs/42/attempts/2', payload['content'])
                        if result == 'success':
                            self.assertIn('CI passed', payload['content'])
                            self.assertIn('CTest: 5 passed', payload['content'])

    def test_successful_manual_collect_posts_report_without_deployment(self):
        plan, records, jobs, artifacts = self.fixture()
        plan['release_type'] = 'Manual'
        for artifact, cell in zip(artifacts, plan['cells']):
            artifact['name'] = ci.artifact_name('Manual', cell)
        ci.write_json('ci-plan.json', plan)
        for index, record in enumerate(records):
            ci.write_json(Path('ci-reports') / str(index) / 'result.json', record)
        os.environ.update(CI_MATRIX_RESULT='success', MANUAL_WEBHOOK_URL='https://discord.invalid/test')
        with redirect_stdout(io.StringIO()), patch.object(ci, 'pages', side_effect=[jobs, artifacts]), \
                patch.object(ci, 'request_json') as send:
            ci.collect(None)
        send.assert_called_once()
        self.assertEqual(send.call_args.args[0], os.environ['MANUAL_WEBHOOK_URL'])
        self.assertIn('Firestorm Manual — CI passed', send.call_args.kwargs['payload']['content'])
        self.assertTrue(ci.read_json('ci-gate.json')['passed'])
        self.assertIn('artifact_ids=', Path(os.environ['GITHUB_OUTPUT']).read_text())

    def test_collection_failure_still_notifies_and_blocks(self):
        plan, _, _, _ = self.fixture()
        ci.write_json('ci-plan.json', plan)
        os.environ['CI_MATRIX_RESULT'] = 'failure'
        captured = io.StringIO()
        # The simulated failure emits a real Actions annotation. Keep it out of
        # the surrounding test runner's output while asserting it is generated.
        with redirect_stdout(captured), patch.object(ci, 'pages', side_effect=ValueError('API unavailable')):
            with patch.object(ci, 'send_report') as send:
                with self.assertRaises(ValueError):
                    ci.collect(None)
                self.assertFalse(send.call_args.args[0]['passed'])
        self.assertIn('::error::CI result collection failed: API unavailable', captured.getvalue())
        self.assertIn('DEPLOYMENT BLOCKED', captured.getvalue())
        self.assertFalse(ci.read_json('ci-gate.json')['passed'])

    def test_notification_delivery_retries_are_bounded_and_redacted(self):
        url = 'https://discord.invalid/private-webhook-token'
        for code, attempts in ((429, 3), (500, 3), (401, 1)):
            with self.subTest(code=code):
                error = HTTPError(url, code, 'request failed', {'Retry-After': '0'}, None)
                with patch.object(ci, 'urlopen', side_effect=error) as send:
                    with patch.object(ci.time, 'sleep'):
                        with self.assertRaises(ValueError) as raised:
                            ci.request_json(url, payload={'content': 'CI failed'})
                self.assertEqual(send.call_count, attempts)
                self.assertNotIn('private-webhook-token', str(raised.exception))

    def test_record_does_not_copy_arbitrary_step_outputs(self):
        cell = ci.matrix()[0]
        os.environ['CI_CELL'] = json.dumps(cell)
        os.environ['CI_STEPS'] = json.dumps({
            'build': {'outcome': 'failure', 'outputs': {'unexpected': 'private-value'}},
            'publish_macos': {'outcome': 'skipped', 'outputs': {}}})
        ci.record(None)
        result = Path('ci-results/result.json').read_text()
        self.assertNotIn('private-value', result)
        self.assertEqual(json.loads(result)['steps']['build'], 'failure')

    def test_compatible_webhook_can_acknowledge_with_plain_text(self):
        response = MagicMock()
        response.__enter__.return_value.read.return_value = b'ok'
        with patch.object(ci, 'urlopen', return_value=response):
            self.assertIsNone(ci.request_json('https://discord.invalid/test', payload={'content': 'failed'}))

    def test_report_prioritizes_failure_over_passed_combinations(self):
        plan, records, jobs, artifacts = self.fixture()
        jobs[-1]['conclusion'] = 'failure'
        gate = ci.check_results(plan, records, jobs, artifacts, 'failure')
        text = ci.report_text(gate, failures_only=True)
        self.assertIn(ci.cell_key(plan['cells'][-1]) + ': FAILED', text)
        self.assertNotIn(ci.cell_key(plan['cells'][0]) + ': PASSED', text)

    def test_deliverables_reject_symbols_only_and_empty_installers(self):
        os.environ['RUNNER_OS'] = 'macOS'
        root = Path('build-darwin-x86_64/newview')
        root.mkdir(parents=True)
        (root / 'symbols.bz2').write_bytes(b'symbols')
        with self.assertRaises(ValueError):
            ci.deliverables(None)
        (root / 'viewer.dmg').touch()
        with self.assertRaises(ValueError):
            ci.deliverables(None)
        (root / 'viewer.dmg').write_bytes(b'installer')
        with patch.object(ci, 'verify_macos_signatures') as verify:
            ci.deliverables(None)
        verify.assert_called_once_with(root / 'viewer.dmg')
        self.assertEqual(ci.read_json('ci-results/deliverables.json')[0]['name'], 'viewer.dmg')

    def test_linux_runner_temp_archive_is_staged_for_upload(self):
        os.environ['RUNNER_OS'] = 'Linux'
        os.environ['RUNNER_TEMP'] = str(Path('runner-temp').resolve())
        Path('runner-temp').mkdir()
        Path('runner-temp/Phoenix-test.tar.xz').write_bytes(b'archive')
        Path('build-linux-x86_64/newview').mkdir(parents=True)
        ci.deliverables(None)
        self.assertTrue(Path('build-linux-x86_64/newview/Phoenix-test.tar.xz').is_file())
        self.assertFalse(Path('runner-temp/Phoenix-test.tar.xz').exists())

    def staged_gate(self, count):
        plan, records, jobs, artifacts = self.fixture(ci.matrix()[:count])
        gate = ci.check_results(plan, records, jobs, artifacts, 'success')
        for row in gate['results']:
            root = Path('downloaded-artifacts')
            if count > 1:
                root /= row['artifact']['name']
            root.mkdir(parents=True, exist_ok=True)
            file = root / 'Phoenix-test.dmg'
            file.write_bytes(b'installer')
            row['deliverables'] = [{'name': file.name, 'size': file.stat().st_size,
                                    'sha256': ci.file_digest(file)}]
        ci.write_json('gate.json', gate)
        return gate

    def test_single_artifact_download_layout(self):
        gate = self.staged_gate(1)
        ci.stage(argparse.Namespace(gate='gate.json'))
        self.assertTrue((Path('to_deploy') / gate['results'][0]['artifact']['name'] / 'Phoenix-test.dmg').is_file())

    def test_multiple_artifact_download_layout(self):
        gate = self.staged_gate(2)
        ci.stage(argparse.Namespace(gate='gate.json'))
        for row in gate['results']:
            self.assertTrue((Path('to_deploy') / row['artifact']['name'] / 'Phoenix-test.dmg').is_file())

    def test_partial_stage_uses_selected_count_and_sets_release_folder(self):
        gate = self.staged_gate(1)
        gate.update(passed=False, matrix_result='abandoned')
        gate['results'].append({'cell': ci.matrix()[1], 'state': 'cancelled', 'artifact': {}})
        ci.write_json('gate.json', gate)
        with patch.dict(os.environ, GITHUB_ENV='deployment-env'):
            ci.stage(argparse.Namespace(gate='gate.json'))
        expected = Path('to_deploy') / gate['results'][0]['artifact']['name'] / 'Phoenix-test.dmg'
        self.assertTrue(expected.is_file())
        self.assertEqual(list(Path('to_deploy').rglob('*.dmg')), [expected])
        self.assertEqual(Path('deployment-env').read_text(), 'FS_RELEASE_FOLDER=nightly\n')

    def test_changed_or_missing_installer_cannot_be_deployed(self):
        self.staged_gate(1)
        Path('downloaded-artifacts/Phoenix-test.dmg').write_bytes(b'tampered!')
        with self.assertRaises(ValueError):
            ci.stage(argparse.Namespace(gate='gate.json'))

    def test_manual_source_requires_current_successful_gate(self):
        plan, records, jobs, artifacts = self.fixture()
        gate = ci.check_results(plan, records, jobs, artifacts, 'success')
        ci.write_json('source-gate/ci-gate.json', gate)
        os.environ['SOURCE_RUN_ID'] = '42'
        run = {'id': 42, 'head_sha': 'abc123', 'run_attempt': 2,
               'path': '.github/workflows/build_viewer.yml'}
        for outcome in ('success', 'failure', 'cancelled'):
            with self.subTest(outcome=outcome), patch.object(ci, 'github', return_value=run):
                with patch.object(ci, 'pages', side_effect=[
                        [{'name': 'CI gate', 'conclusion': outcome}], artifacts]):
                    if outcome == 'success':
                        ci.verify_source(None)
                    else:
                        with self.assertRaises(ValueError):
                            ci.verify_source(None)
        run['run_attempt'] = 3
        with patch.object(ci, 'github', return_value=run), self.assertRaises(ValueError):
            ci.verify_source(None)

    @unittest.skipUnless(shutil.which('cmake') and shutil.which('ctest'), 'CMake required')
    def test_real_ctest_pass_failure_and_zero_test_runs(self):
        for case in ('pass', 'fail', 'empty'):
            with self.subTest(case=case):
                source = Path(case)
                source.mkdir()
                (source / 'CMakeLists.txt').write_text('''cmake_minimum_required(VERSION 3.21)
project(CIHarness NONE)
option(LL_TESTS "Tests" ON)
enable_testing()
add_custom_target(BUILD_TESTS)
''' + (f'add_test(NAME sample COMMAND "${{CMAKE_COMMAND}}" -E {"true" if case == "pass" else "false"})\n' if case != 'empty' else ''))
                subprocess.run(['cmake', '-S', str(source), '-B', 'build-check'],
                               check=True, stdout=subprocess.DEVNULL)
                # Remove the preceding run's XML to also exercise missing-report behaviour.
                shutil.rmtree('ci-results', ignore_errors=True)
                captured = io.StringIO()
                with redirect_stdout(captured):
                    if case == 'pass':
                        ci.run_tests(argparse.Namespace(timeout=5))
                    else:
                        with self.assertRaises(ValueError):
                            ci.run_tests(argparse.Namespace(timeout=5))
                self.assertEqual(ci.read_json('ci-results/tests.json')['state'],
                                 'passed' if case == 'pass' else 'failed')
                shutil.rmtree('build-check')


class CIDeployRecheck(Workspace):
    def setUp(self):
        super().setUp()
        plan, self.records, self.jobs, self.artifacts = self.fixture()
        plan.update(release_type='Beta', signing_required=True)
        for record, artifact in zip(self.records, self.artifacts):
            artifact['name'] = ci.artifact_name('Beta', record['cell'])
            record['deliverables'][0]['signature_verified'] = True
        self.records[0]['attempt'] = '1'
        self.jobs.append(dict(self.jobs[0], id=100, run_attempt=1))
        self.gate = ci.check_results(plan, self.records[1:], self.jobs, self.artifacts, 'success')
        self.jobs.append({'id': 101, 'name': 'CI gate', 'run_attempt': 2, 'conclusion': 'failure'})
        self.gate_path = Path('source-gate/ci-gate.json')
        ci.write_json(self.gate_path, self.gate)
        self.run = {'id': 42, 'head_sha': 'abc123', 'run_attempt': 2, 'event': 'push',
                    'head_branch': '7.4.x_preview', 'status': 'completed', 'conclusion': 'failure',
                    'path': '.github/workflows/build_viewer.yml'}
        os.environ.update(SOURCE_RUN_ID='42', RECHECK_CI='true', GITHUB_RUN_ID='99', GITHUB_SHA='deploy-sha')

    def verify(self):
        for record in self.records:
            cell = ci.cell_key(record['cell']).replace('/', '-')
            root = Path('ci-reports') / f"ci-result-{cell}-{record['attempt']}"
            ci.write_json(root / 'result.json', record)
        listings = {
            ('actions/runs/42/jobs?filter=all', 'jobs'): self.jobs,
            ('actions/runs/42/attempts/2/jobs', 'jobs'): self.jobs[-1:],
            ('actions/runs/42/artifacts', 'artifacts'): self.artifacts,
        }
        with redirect_stdout(io.StringIO()), patch.object(ci, 'send_report') as send, \
                patch.object(ci, 'github', side_effect={'actions/runs/42': self.run}.__getitem__), \
                patch.object(ci, 'pages', side_effect=lambda path, key: listings[(path, key)]):
            try:
                ci.verify_source(None)
            finally:
                send.assert_not_called()

    def test_failed_source_gate_can_be_rechecked_only_with_opt_in(self):
        with patch.dict(os.environ, RECHECK_CI='false'), self.assertRaises(ValueError):
            self.verify()
        self.assertFalse(ci.read_json(self.gate_path)['passed'])
        self.verify()
        gate = ci.read_json(self.gate_path)
        self.assertTrue(gate['passed'])
        self.assertEqual(gate['attempt'], '2')
        self.assertEqual(gate['sha'], 'abc123')
        self.assertEqual([row['artifact']['id'] for row in gate['results']],
                         [artifact['id'] for artifact in self.artifacts])
        output = dict(line.split('=', 1) for line in Path(os.environ['GITHUB_OUTPUT']).read_text().splitlines())
        self.assertEqual(output, {'artifact_ids': ','.join(str(artifact['id']) for artifact in self.artifacts),
                                  'release_type': 'Beta', 'version': '7.3.0', 'build': '123'})

    def test_recheck_rejects_stale_gate_and_unsuccessful_matrix(self):
        for change in ({'attempt': '1'}, {'matrix_result': 'failure'}, {'signing_required': False}):
            with self.subTest(change=change), self.assertRaises(ValueError):
                ci.write_json(self.gate_path, dict(self.gate, **change))
                self.verify()
        self.assertFalse(Path(os.environ['GITHUB_OUTPUT']).exists())

    def nightly_source_with_mac_failures(self, matrix_result):
        self.run.update(event='schedule', head_branch='master')
        plan = dict(self.gate, release_type='Nightly', signing_required=False)
        for record, artifact in zip(self.records, self.artifacts):
            artifact['name'] = ci.artifact_name('Nightly', record['cell'])
        for job in self.jobs[:2]:
            job.update(conclusion='cancelled', steps=[], runner_id=0, runner_name='')
        for job in self.jobs[2:4]:
            job.update(conclusion='failure', steps=[{'name': 'build', 'conclusion': 'failure'}])
        for record in self.records[2:4]:
            record['steps']['build'] = 'failure'
        self.records = self.records[2:]
        gate = ci.check_results(plan, self.records, self.jobs, self.artifacts, matrix_result)
        ci.write_json(self.gate_path, gate)

    def test_nightly_recheck_outputs_only_verified_artifacts(self):
        self.nightly_source_with_mac_failures('abandoned')
        saved_gate = ci.read_json(self.gate_path)
        for matrix_result in ('abandoned', 'failure'):
            with self.subTest(matrix_result=matrix_result):
                ci.write_json(self.gate_path, dict(saved_gate, matrix_result=matrix_result))
                with patch.dict(os.environ, RECHECK_CI='false'), self.assertRaises(ValueError):
                    self.verify()
                Path('outputs').write_text('')
                self.verify()
                gate = ci.read_json(self.gate_path)
                self.assertFalse(gate['passed'])
                self.assertEqual(len(gate['results']), 12)
                self.assertEqual(gate['matrix_result'], matrix_result)
                self.assertNotIn('retry_cells', gate)
                output = dict(line.split('=', 1) for line in Path('outputs').read_text().splitlines())
                self.assertEqual(output['artifact_ids'], ','.join(map(str, range(5, 13))))
                self.assertEqual(output['release_type'], 'Nightly')
                self.assertIn('PARTIAL DEPLOYMENT ALLOWED FOR 8 VERIFIED BUILDS',
                              Path('summary').read_text())

    def test_recheck_rejects_cancelled_or_mislabeled_nightly_source(self):
        self.nightly_source_with_mac_failures('abandoned')
        for run_change in ({'conclusion': 'cancelled'}, {'event': 'workflow_dispatch'},
                           {'event': 'push', 'head_branch': '7.4.x_preview'}, {'status': 'in_progress'}):
            with self.subTest(run_change=run_change), patch.dict(self.run, run_change), self.assertRaises(ValueError):
                self.verify()
        gate = ci.read_json(self.gate_path)
        ci.write_json(self.gate_path, dict(gate, matrix_result='cancelled'))
        with self.assertRaises(ValueError):
            self.verify()
        self.assertFalse(Path('outputs').exists())

    def test_recheck_rejects_failed_jobs_incomplete_reports_unsigned_or_expired_artifacts(self):
        changes = [
            (self.jobs[0], {'conclusion': 'failure'}),
            (self.records[0], {'steps': {}}),
            (self.records[0]['deliverables'][0], {'signature_verified': False}),
            (self.artifacts[0], {'expired': True}),
        ]
        for target, change in changes:
            with self.subTest(change=change), patch.dict(target, change), self.assertRaises(ValueError):
                self.verify()
            self.assertEqual(ci.read_json(self.gate_path), self.gate)
        self.assertFalse(Path(os.environ['GITHUB_OUTPUT']).exists())


class CISigning(Workspace):
    def test_signing_policy(self):
        for channel in ci.CHANNELS:
            with self.subTest(channel=channel):
                self.assertEqual(ci.signing_required(channel), channel in ('Release', 'Beta'))
                self.assertTrue(ci.signing_required(channel, override=True))
                self.assertTrue(ci.signing_required(channel, platform='macOS'))

    def test_prepare_records_the_same_signing_policy_for_builds_and_gate(self):
        version = Path('indra/newview/VIEWER_VERSION_FS.txt')
        version.parent.mkdir(parents=True)
        version.write_text('7.3.0')
        for event, branch, override, expected in (
                ('push', 'Firestorm7.3.0', 'false', True),
                ('push', '7.3preview', 'false', True),
                ('schedule', 'Firestorm7.3.0', 'false', False),
                ('workflow_dispatch', 'Firestorm7.3.0', 'false', False),
                ('workflow_dispatch', 'Firestorm7.3.0', 'true', True)):
            os.environ.update(GITHUB_EVENT_NAME=event, GITHUB_REF_NAME=branch, OVERRIDE_SIGNING=override)
            Path(os.environ['GITHUB_OUTPUT']).write_text('')
            with self.subTest(event=event, branch=branch, override=override):
                with patch.object(ci.subprocess, 'check_output', return_value='123'):
                    ci.prepare(argparse.Namespace(mac_only=False))
                self.assertEqual(ci.read_json('ci-plan.json')['signing_required'], expected)
                self.assertIn('signing_required=' + str(expected).lower(),
                              Path(os.environ['GITHUB_OUTPUT']).read_text().splitlines())
                self.assertIn('macos_signing_required=true',
                              Path(os.environ['GITHUB_OUTPUT']).read_text().splitlines())

    def test_unsigned_windows_builds_ignore_inherited_signing_configuration(self):
        for channel in ('Nightly', 'Manual', 'Profiling', 'Alpha'):
            os.environ.update(RUNNER_OS='Windows', FS_RELEASE_TYPE=channel,
                              CI_SIGNING_REQUIRED='false', SIGNTOOL_PATH='signtool',
                              CODESIGNING_DLIB_PATH='signing.dll', CODESIGNING_METADATA_PATH='metadata.json',
                              build_secrets_checkout='signing')
            with self.subTest(channel=channel), patch.object(ci.subprocess, 'run') as run:
                ci.build(None)
                env = run.call_args.kwargs['env']
                self.assertEqual(env['CI_SIGNING_REQUIRED'], 'false')
                for name in ('SIGNTOOL_PATH', 'CODESIGNING_DLIB_PATH', 'CODESIGNING_METADATA_PATH'):
                    self.assertNotIn(name, env)
                self.assertEqual(os.environ['SIGNTOOL_PATH'], 'signtool')

    def test_required_windows_builds_reject_missing_configuration_before_build(self):
        for channel in ('Release', 'Beta', 'Manual'):
            os.environ.update(RUNNER_OS='Windows', FS_RELEASE_TYPE=channel,
                              CI_SIGNING_REQUIRED='true' if channel == 'Manual' else 'false')
            with self.subTest(channel=channel), patch.object(ci.subprocess, 'run') as run:
                with self.assertRaises(ValueError):
                    ci.build(None)
                run.assert_not_called()

    def test_required_macos_build_cannot_fall_back_to_ad_hoc_signing(self):
        for channel in ci.CHANNELS:
            os.environ.update(RUNNER_OS='macOS', FS_RELEASE_TYPE=channel, CI_SIGNING_REQUIRED='false')
            with self.subTest(channel=channel), patch.object(ci.subprocess, 'run') as run:
                with self.assertRaises(ValueError):
                    ci.build(None)
                run.assert_not_called()

    def test_required_ci_builds_preserve_signing_configuration(self):
        secrets = Path('signing/code-signing-osx')
        secrets.mkdir(parents=True)
        (secrets / 'password.txt').write_text('fixture')
        (secrets / 'notarize_creds.sh').write_text('fixture')
        for platform in ('Windows', 'macOS'):
            policies = [('Release', 'false'), ('Beta', 'false'), ('Manual', 'true')]
            if platform == 'macOS':
                policies.extend((channel, 'false') for channel in ('Nightly', 'Alpha', 'Manual', 'Profiling'))
            for channel, override in policies:
                os.environ.update(RUNNER_OS=platform, FS_RELEASE_TYPE=channel,
                                  CI_SIGNING_REQUIRED=override, SIGNTOOL_PATH='signtool',
                                  CODESIGNING_DLIB_PATH='signing.dll', CODESIGNING_METADATA_PATH='metadata.json',
                                  build_secrets_checkout='signing', addrsize='64')
                with self.subTest(platform=platform, channel=channel), patch.object(ci.subprocess, 'run') as run:
                    ci.build(None)
                    self.assertEqual(run.call_args.args[0],
                                     ['autobuild', 'build', '-c', 'ReleaseFS', '-A64', '--no-configure'])
                    self.assertTrue(run.call_args.kwargs['check'])
                    env = run.call_args.kwargs['env']
                    self.assertEqual(env['CI_SIGNING_REQUIRED'], 'true')
                    normalized = {key.lower(): value for key, value in env.items()}
                    for name in ('SIGNTOOL_PATH', 'CODESIGNING_DLIB_PATH',
                                 'CODESIGNING_METADATA_PATH', 'build_secrets_checkout'):
                        self.assertEqual(normalized[name.lower()], os.environ[name])

    def windows_package(self, channel='Release', grid='sl'):
        os.environ.update(RUNNER_OS='Windows', FS_RELEASE_TYPE=channel,
                          CI_SIGNING_REQUIRED='false', SIGNTOOL_PATH='signtool',
                          CODESIGNING_DLIB_PATH='signing.dll', CODESIGNING_METADATA_PATH='metadata.json',
                          CI_CELL=json.dumps({'grid': grid}))
        root = Path('build-vc170-64/newview/Release')
        root.mkdir(parents=True, exist_ok=True)
        ci.write_json(root / 'build_data.json', {'Executable': 'Firestorm.exe'})
        names = ['Firestorm.exe', 'slplugin.exe', 'llwebrtc.dll', 'llplugin/dullahan_host.exe', 'ViewerSetup.exe']
        if grid == 'os':
            names.append('SLVoice.exe')
        for name in names:
            file = root / name
            file.parent.mkdir(parents=True, exist_ok=True)
            file.write_bytes(b'fixture')
        return root, names

    def test_required_windows_deliverables_verify_installer_and_all_signing_targets(self):
        for grid in ('sl', 'os'):
            with self.subTest(grid=grid):
                root, names = self.windows_package(grid=grid)
                with patch.object(ci.subprocess, 'run') as run:
                    ci.deliverables(None)
                verified = {Path(call.args[0][-1]).relative_to(root).as_posix()
                            for call in run.call_args_list}
                self.assertEqual(verified, set(names))
                self.assertTrue(all(call.args[0][:4] == ['signtool', 'verify', '/pa', '/all']
                                    and call.kwargs['check'] for call in run.call_args_list))
                self.assertTrue(ci.read_json('ci-results/deliverables.json')[0]['signature_verified'])

    def test_unsigned_or_invalid_windows_signatures_block_deliverables(self):
        self.windows_package(channel='Beta')
        with patch.object(ci.subprocess, 'run', side_effect=subprocess.CalledProcessError(1, 'signtool')):
            with self.assertRaises(ValueError):
                ci.deliverables(None)
        self.assertFalse(Path('ci-results/deliverables.json').exists())

    def test_missing_required_windows_binary_blocks_deliverables(self):
        root, _ = self.windows_package(grid='os')
        (root / 'SLVoice.exe').unlink()
        with patch.object(ci.subprocess, 'run'), self.assertRaises(ValueError):
            ci.deliverables(None)

    def test_nightly_deliverables_do_not_require_signatures_unless_overridden(self):
        self.windows_package(channel='Nightly')
        with patch.object(ci.subprocess, 'run') as run:
            ci.deliverables(None)
            run.assert_not_called()
        os.environ['CI_SIGNING_REQUIRED'] = 'true'
        with patch.object(ci.subprocess, 'run') as run:
            ci.deliverables(None)
            self.assertEqual(run.call_count, 5)

    def test_gate_rejects_unverified_release_beta_and_override_windows_artifacts(self):
        for channel, override in (('Release', False), ('Beta', False), ('Manual', True)):
            plan, records, jobs, artifacts = self.fixture([{'os': 'windows-2022', 'grid': 'sl', 'variant': 'avx'}])
            plan.update(release_type=channel, signing_required=override)
            artifacts[0]['name'] = ci.artifact_name(channel, plan['cells'][0])
            with self.subTest(channel=channel):
                gate = ci.check_results(plan, records, jobs, artifacts, 'success')
                self.assertFalse(gate['passed'])
                self.assertIn('Required Windows signatures were not verified', ci.report_text(gate))
                records[0]['deliverables'][0]['signature_verified'] = True
                self.assertTrue(ci.check_results(plan, records, jobs, artifacts, 'success')['passed'])

    def test_gate_rejects_unverified_macos_artifacts_on_every_channel(self):
        for channel in ci.CHANNELS:
            plan, records, jobs, artifacts = self.fixture([{'os': 'macos-15', 'grid': 'sl', 'variant': 'avx'}])
            plan.update(release_type=channel, signing_required=False)
            artifacts[0]['name'] = ci.artifact_name(channel, plan['cells'][0])
            records[0]['deliverables'][0].pop('signature_verified')
            with self.subTest(channel=channel):
                gate = ci.check_results(plan, records, jobs, artifacts, 'success')
                self.assertFalse(gate['passed'])
                self.assertIn('Required macOS signatures were not verified', ci.report_text(gate))
                records[0]['deliverables'][0]['signature_verified'] = True
                self.assertTrue(ci.check_results(plan, records, jobs, artifacts, 'success')['passed'])

    def test_macos_deliverables_verify_shipped_app_and_always_detach(self):
        os.environ.update(RUNNER_OS='macOS', FS_RELEASE_TYPE='Nightly', CI_SIGNING_REQUIRED='false')
        root = Path('build-darwin-universal/newview')
        root.mkdir(parents=True)
        installer = root / 'Phoenix-test.dmg'
        installer.write_bytes(b'fixture')
        for failure in (None, 'attach', 'codesign', 'stapler', 'connection',
                        'missing-app', 'extra-app', 'detach'):
            report = Path('ci-results/deliverables.json')
            report.unlink(missing_ok=True)
            def command(args, **kwargs):
                self.assertTrue(kwargs['check'])
                phase = args[1] if args[0] == 'hdiutil' else args[0]
                if phase == failure or (args[:2] == ['xcrun', 'stapler'] and failure == 'stapler'):
                    raise subprocess.CalledProcessError(1, args)
                if args[:2] == ['xcrun', 'stapler'] and failure == 'connection':
                    raise subprocess.CalledProcessError(
                        68, args, output='Error Domain=NSURLErrorDomain Code=-1005\n')
                if phase == 'attach':
                    mount = Path(args[args.index('-mountpoint') + 1])
                    if failure != 'missing-app':
                        (mount / 'Firestorm Nightly.app').mkdir()
                    if failure == 'extra-app':
                        (mount / 'Other.app').mkdir()
                return subprocess.CompletedProcess(args, 0, stdout='')
            with self.subTest(failure=failure), \
                    patch.object(ci.subprocess, 'run', side_effect=command) as run, \
                    patch.object(ci.time, 'sleep'):
                if failure:
                    with self.assertRaises((ValueError, subprocess.CalledProcessError)):
                        ci.deliverables(None)
                    self.assertFalse(report.exists())
                else:
                    ci.deliverables(None)
                    self.assertTrue(ci.read_json(report)[0]['signature_verified'])
                    commands = [call.args[0] for call in run.call_args_list]
                    self.assertEqual(commands[0][-1], str(installer.resolve()))
                    self.assertIn('-readonly', commands[0])
                    self.assertEqual(commands[1][:-1],
                                     ['codesign', '--verify', '--deep', '--strict', '--verbose=2'])
                    self.assertEqual(commands[2][:-1], ['xcrun', 'stapler', 'validate'])
                    self.assertEqual(commands[1][-1], commands[2][-1])
                if failure != 'attach':
                    self.assertEqual(run.call_args.args[0][:2], ['hdiutil', 'detach'])


class StaplerValidation(unittest.TestCase):
    def test_connection_loss_retries_then_succeeds_and_logs_every_attempt(self):
        command = ['xcrun', 'stapler', 'validate', '/mounted/Firestorm.app']
        outputs = ['Error Domain=NSURLErrorDomain Code=-1005 connection lost\n'] * 4
        outputs.append('The validate action worked!\n')
        results = [subprocess.CalledProcessError(68, command, output=text)
                   for text in outputs[:-1]]
        results.append(subprocess.CompletedProcess(command, 0, stdout=outputs[-1]))
        captured = io.StringIO()
        with patch.object(ci.subprocess, 'run', side_effect=results) as run, \
                patch.object(ci.time, 'sleep') as sleep, redirect_stdout(captured):
            ci.validate_macos_ticket(Path(command[-1]))
        self.assertEqual(run.call_count, 5)
        self.assertEqual([call.args[0] for call in sleep.call_args_list], [5, 10, 20, 40])
        self.assertEqual(captured.getvalue().count(outputs[0]), 4)
        self.assertIn(outputs[-1], captured.getvalue())
        for call in run.call_args_list:
            self.assertEqual(call.args[0], command)
            self.assertEqual(call.kwargs, dict(check=True, stdout=subprocess.PIPE,
                                              stderr=subprocess.STDOUT, text=True, errors='replace'))

    def test_connection_loss_exhaustion_raises_and_preserves_output(self):
        error = subprocess.CalledProcessError(
            68, ['xcrun', 'stapler', 'validate', 'viewer.app'],
            output='Error Domain=NSURLErrorDomain Code=-1005 connection lost\n')
        captured = io.StringIO()
        with patch.object(ci.subprocess, 'run', side_effect=error) as run, \
                patch.object(ci.time, 'sleep') as sleep, redirect_stdout(captured), \
                self.assertRaises(subprocess.CalledProcessError) as raised:
            ci.validate_macos_ticket('viewer.app')
        self.assertIs(raised.exception, error)
        self.assertEqual(run.call_count, 5)
        self.assertEqual([call.args[0] for call in sleep.call_args_list], [5, 10, 20, 40])
        self.assertEqual(captured.getvalue().count(error.stdout), 5)

    def test_other_failures_are_not_retried(self):
        for output in (None, 'The validate action failed! Error 68.\n',
                       'No stapled ticket found.\n',
                       'Error Domain=NSURLErrorDomain Code=-10050\n'):
            error = subprocess.CalledProcessError(68, ['xcrun'], output=output)
            with self.subTest(output=output), \
                    patch.object(ci.subprocess, 'run', side_effect=error) as run, \
                    patch.object(ci.time, 'sleep') as sleep, redirect_stdout(io.StringIO()), \
                    self.assertRaises(subprocess.CalledProcessError) as raised:
                ci.validate_macos_ticket('viewer.app')
            self.assertIs(raised.exception, error)
            run.assert_called_once()
            sleep.assert_not_called()


class Signing(Workspace):
    def setUp(self):
        super().setUp()
        self.manifest = manifest_module.FSViewerManifest()
        self.manifest.args = {'configuration': 'Release', 'viewer_flavor': 'hvk'}
        self.manifest.final_exe = lambda: 'viewer.exe'

    def test_windows_missing_tools_skip_signing(self):
        for policy in (None, 'true', 'false'):
            for config in ({}, {'SIGNTOOL_PATH': 'signtool'},
                           {'CODESIGNING_DLIB_PATH': 'signing.dll',
                            'CODESIGNING_METADATA_PATH': 'metadata.json'}):
                env = dict(config)
                if policy is not None:
                    env['CI_SIGNING_REQUIRED'] = policy
                with self.subTest(policy=policy, config=config), patch.dict(os.environ, env, clear=True):
                    captured = io.StringIO()
                    with patch.object(manifest_module.subprocess, 'check_call') as sign, redirect_stdout(captured):
                        self.manifest.fs_sign_win_binaries()
                        self.manifest.fs_sign_win_installer({'installer_file': 'Setup.exe'})
                    sign.assert_not_called()
                    self.assertEqual(captured.getvalue().count('Skipping signing process.'), 2)

    def test_windows_signing_attempts_all_configured_files(self):
        for policy in (None, 'true', 'false'):
            for flavor in ('hvk', 'oss'):
                env = dict(SIGNTOOL_PATH='signtool', CODESIGNING_DLIB_PATH='signing.dll',
                           CODESIGNING_METADATA_PATH='metadata.json')
                if policy is not None:
                    env['CI_SIGNING_REQUIRED'] = policy
                self.manifest.args['viewer_flavor'] = flavor
                with self.subTest(policy=policy, flavor=flavor), patch.dict(os.environ, env, clear=True):
                    with patch.object(manifest_module.subprocess, 'check_call') as sign, redirect_stdout(io.StringIO()):
                        self.manifest.fs_sign_win_binaries()
                        self.manifest.fs_sign_win_installer({'installer_file': 'Setup.exe'})
                    expected = ['Release\\slplugin.exe', 'Release\\llwebrtc.dll',
                                'Release\\llplugin\\dullahan_host.exe', 'Release\\viewer.exe']
                    if flavor == 'oss':
                        expected.append('Release\\SLVoice.exe')
                    expected.append('Release\\Setup.exe')
                    self.assertEqual([call.args[0][-1] for call in sign.call_args_list], expected)
                    for call in sign.call_args_list:
                        self.assertEqual(call.args[0][:2], ['signtool', 'sign'])
                        self.assertEqual(call.args[0][-5:-1],
                                         ['/dlib', 'signing.dll', '/dmdf', 'metadata.json'])

    def test_windows_signing_errors_are_reported_without_aborting(self):
        os.environ.update(CI_SIGNING_REQUIRED='true', SIGNTOOL_PATH='signtool',
                          CODESIGNING_DLIB_PATH='signing.dll', CODESIGNING_METADATA_PATH='metadata.json')
        for error in (subprocess.CalledProcessError(1, 'signtool'), OSError('tool unavailable'),
                      TypeError('invalid signing argument')):
            with self.subTest(error=type(error).__name__):
                captured = io.StringIO()
                with patch.object(manifest_module.subprocess, 'check_call', side_effect=error) as sign:
                    with redirect_stdout(captured):
                        self.manifest.fs_sign_win_binaries()
                        self.manifest.fs_sign_win_installer({'installer_file': 'Setup.exe'})
                self.assertEqual(sign.call_count, 5)
                self.assertEqual(captured.getvalue().count("Couldn't sign binary:"), 4)
                self.assertIn("Couldn't sign windows installer: Release\\Setup.exe", captured.getvalue())

    def notarize(self, status='Accepted', submit_exit='0', staple_fail='false'):
        bins = Path('bin')
        bins.mkdir(exist_ok=True)
        commands = {
            'ditto': '#!/bin/bash\ntouch "${@: -1}"\n',
            'sleep': '#!/bin/sh\nexit 0\n',
            'xcrun': '''#!/bin/bash
if [[ $1 == notarytool ]]; then
    echo '{"id":"submission-id","status":"'"$MOCK_STATUS"'"}'
    exit "$MOCK_SUBMIT_EXIT"
fi
echo staple >> "$STAPLE_LOG"
[[ $MOCK_STAPLE_FAIL != true ]]
'''}
        for name, content in commands.items():
            path = bins / name
            path.write_text(content)
            path.chmod(0o755)
        config = Path('secrets/code-signing-osx')
        config.mkdir(parents=True, exist_ok=True)
        (config / 'notarize_creds.sh').write_text('USERNAME=test\nPASSWORD=test\nASC_PROVIDER=test\n')
        Path('Viewer.app').mkdir(exist_ok=True)
        env = dict(os.environ, PATH=str(bins.resolve()) + os.pathsep + os.environ['PATH'],
                   PYTHON=sys.executable, build_secrets_checkout=str(Path('secrets').resolve()),
                   MOCK_STATUS=status, MOCK_SUBMIT_EXIT=submit_exit,
                   MOCK_STAPLE_FAIL=staple_fail, STAPLE_LOG=str(Path('staples').resolve()))
        return subprocess.run(['bash', str(ROOT / 'indra/newview/installers/darwin/apple-notarize.sh'),
                               str(Path('Viewer.app').resolve())], env=env, capture_output=True, text=True)

    def test_rejected_notarization_id_is_not_acceptance(self):
        self.assertNotEqual(self.notarize(status='Invalid').returncode, 0)
        self.assertFalse(Path('staples').exists())

    def test_notarytool_failure_is_fatal(self):
        self.assertEqual(self.notarize(submit_exit='7').returncode, 7)
        self.assertFalse(Path('staples').exists())

    def test_accepted_notarization_is_stapled(self):
        self.assertEqual(self.notarize().returncode, 0)
        self.assertEqual(Path('staples').read_text().splitlines(), ['staple'])
        self.assertFalse(Path('Viewer.zip').exists())

    def test_stapling_exhaustion_is_fatal(self):
        self.assertEqual(self.notarize(staple_fail='true').returncode, 65)
        self.assertEqual(len(Path('staples').read_text().splitlines()), 5)

    def test_required_notarization_cannot_be_skipped(self):
        os.environ.update(SKIP_NOTARIZATION='true', CI_SIGNING_REQUIRED='true')
        self.assertNotEqual(self.notarize().returncode, 0)


if __name__ == '__main__':
    unittest.main()
