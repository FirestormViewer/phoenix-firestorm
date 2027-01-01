#!/bin/python3
import argparse
import hashlib
import json
import os
import sys
import zipfile
import glob
import shutil
from datetime import datetime, timezone
from pathlib import Path
from typing import Tuple

from build_config import BuildConfig

MANIFEST_NAME = "deployment-manifest.json"
INSTALLER_PATTERNS = {
    "windows": "*Setup.exe",
    "mac": "*.dmg",
    "linux": "Phoenix*.tar.xz",
}

def get_current_date_str():
    now = datetime.now(timezone.utc)
    day = now.day
    month = now.month
    year = now.year
    return f"{day}{month}{year}"

def generate_secret(secret_key):
    current_date = get_current_date_str()
    data = secret_key + current_date
    secret_for_api = hashlib.sha1(data.encode()).hexdigest()
    return secret_for_api

# run a command line subshell and return the output

# We want to get the following output by looping over the files
# DOWNLOADS
# -------------------------------------------------------------------------------------------------------

# Windows for SL 64 bit
# https://downloads.firestormviewer.org/preview/windows/Phoenix-Firestorm-Releasex64-6-6-8-68355_Setup.exe

# MD5: 3094776F5DB11B6A959B0F3AED068C6A

# Windows for SL 32 bit
# https://downloads.firestormviewer.org/preview/windows/Phoenix-Firestorm-Release-6-6-8-68355_Setup.exe

# MD5: 2F960B3353971FFF63307B5210D306F5

# Windows for Opensim 64bit
# https://downloads.firestormviewer.org/preview/windows/Phoenix-FirestormOS-Releasex64-6-6-8-68355_Setup.exe

# MD5: 6218D7B826538BB956699F9581532ECE

# Windows for Opensim 32bit
# https://downloads.firestormviewer.org/preview/windows/Phoenix-FirestormOS-Release-6-6-8-68355_Setup.exe

# MD5: D636CAFD287B4C8B96D726FE2A145327

# -------------------------------------------------------------------------------------------------------
# Mac OSX for SL
# https://downloads.firestormviewer.org/preview/mac/Phoenix-Firestorm-Releasex64-6-6-8-68355.dmg

# MD5: DA5AF534690328078B0B7BCEEA8D6959

# Mac OSX for Opensim
# https://downloads.firestormviewer.org/preview/mac/Phoenix-FirestormOS-Releasex64-6-6-8-68355.dmg

# MD5: 16CA020E73760D8205E2314D07EEC90E

# -------------------------------------------------------------------------------------------------------
# Linux for SL
# https://downloads.firestormviewer.org/preview/linux/Phoenix-Firestorm-Releasex64-6-6-8-68355.tar.xz

# MD5: 1A0C50065077B92889FFBC651E4278E4

# Linux for Opensim
# https://downloads.firestormviewer.org/preview/linux/Phoenix-FirestormOS-Releasex64-6-6-8-68355.tar.xz

# MD5: 9D5D8021F376194B42F6E7D8E537E45E

# -------------------------------------------------------------------------------------------------------
def get_md5(mdfile):
    with open(mdfile, "rb") as stream:
        md5sum = hashlib.file_digest(stream, "md5").hexdigest()
    print(f"generating md5sum for {mdfile} as {md5sum}")
    return md5sum

def flatten_tree(tree_root):
    print(f"Flattening tree {tree_root}")
    for root, flatten_dirs, files in os.walk(tree_root, topdown=False):
        for file in files:
            if root == tree_root:
                continue
            # Construct the full path to the file
            file_path = os.path.join(root, file)
            # Move the file to the root directory
            shutil.move(file_path, tree_root)
        for dir in flatten_dirs:
            # Construct the full path to the subdirectory
            subdir_path = os.path.join(root, dir)
            # Delete the subdirectory and its contents
            shutil.rmtree(subdir_path)

def get_build_variables():
    """
    Extracts initial build variables from environment variables.
    In practice these are set from the outputs of the earlier matrix commands.
    Returns:
        dict: A dictionary containing 'version' and 'build_number'.
    """
    version = os.environ.get('FS_VIEWER_VERSION')
    build_number = os.environ.get('FS_VIEWER_BUILD')
    release_type = os.environ.get('FS_VIEWER_RELEASE_TYPE')

    if not version or not build_number or not release_type or int(build_number) < 1:
        raise ValueError("Set FS_VIEWER_VERSION, FS_VIEWER_BUILD and FS_VIEWER_RELEASE_TYPE.")

    return {
        'version': version,
        'build_number': build_number,
        'release_type': release_type,
    }

def extract_vars_from_zipfile_name(file_path: str) -> Tuple[str, str, str, str, str, str]:
    """
    Extract variables from an artifact zip file name.

    The expected filename format is:
        {build_Type}-{platform}-{platform_ver}-{variant}-{grid}-artifacts.zip

    Args:
        file_path (str): The full path to the zip file.

    Returns:
        Tuple containing:
            filename (str): The basename of the file.
            build_type (str)
            platform (str)
            platform_ver (str)
            variant (str)
            grid (str)

    Raises:
        ValueError: If the filename does not conform to the expected format.
    """
    # Use pathlib for path manipulations
    path = Path(file_path)
    filename = path.name

    # Remove the .zip extension
    name_without_ext = path.stem

    # Expected suffix after the main parts
    expected_suffix = "artifacts"
    parts = name_without_ext.split('-')

    if len(parts) != 6:
        raise ValueError(f"Filename '{filename}' does not have the expected parts separated by '-'.")

    # Unpack the parts
    build_type, platform, platform_ver, variant, grid, suffix = parts[:6]

    if suffix.lower() != expected_suffix:
        raise ValueError(f"Filename '{filename}' does not end with '-{expected_suffix}'.")

    # Return the extracted variables, applying lower() where needed
    return (
        filename,
        build_type,
        platform.lower(),
        platform_ver.lower(),
        variant.lower(),
        grid.lower()
    )

def unpack_artifacts(path_to_artifacts_directory, config, release_type):
    build_folder = config.build_type_hosted_folder.get(release_type)
    if not build_folder or release_type == "Unknown":
        raise ValueError(f"Unsupported build type {release_type}")
    build_type_dir = path_to_artifacts_directory / build_folder
    if build_type_dir.exists():
        raise ValueError(f"Deployment folder already exists: {build_type_dir}")

    artifacts = sorted(path_to_artifacts_directory.glob("*.zip"))
    if not artifacts:
        raise ValueError("No staged viewer artifacts to deploy")
    build_type_info = {
        "build_type": release_type,
        "build_type_folder": build_folder,
        "build_type_fullpath": str(build_type_dir),
        "os_folders": [],
    }
    installers = {}
    for artifact in artifacts:
        filename, build_type, platform, _, variant, grid = extract_vars_from_zipfile_name(artifact)
        os_folder = config.os_hosted_folder.get(platform)
        if (build_type != release_type or os_folder not in INSTALLER_PATTERNS
                or variant not in ("avx", "regular") or grid not in ("sl", "os")):
            raise ValueError(f"Unexpected viewer artifact: {filename}")

        destination = build_type_dir / os_folder
        pattern = INSTALLER_PATTERNS[os_folder]
        if artifact.is_file():
            with zipfile.ZipFile(artifact) as archive:
                names = [Path(entry.filename).name for entry in archive.infolist()
                         if not entry.is_dir() and Path(entry.filename).match(pattern)]
                archive.extractall(destination)
        else:
            names = [file.name for file in artifact.rglob(pattern) if file.is_file()]
            shutil.copytree(artifact, destination, dirs_exist_ok=True)
        if len(names) != 1:
            raise ValueError(f"Expected one installer or archive in {filename}, found {len(names)}")

        file_key = f"{grid.upper()}-{variant}-{os_folder}"
        installer = (os_folder, names[0])
        if file_key in installers or installer in installers.values():
            raise ValueError(f"Duplicate installer in {filename}")
        installers[file_key] = installer
        if os_folder not in build_type_info["os_folders"]:
            build_type_info["os_folders"].append(os_folder)
    return build_type_info, installers


def restructure_folders(build_type_info):
    print(f"Restructuring folders for build_type {build_type_info['build_type']}")
    build_type_dir = build_type_info["build_type_fullpath"]
    if not os.path.exists(build_type_dir):
        print(f"Unexpected error: path {build_type_dir} does not exist, even though it was in the set.")
        raise FileNotFoundError
    # loop over the folder in the build_type_dir
    for platform_folder in build_type_info["os_folders"]:
        print(f"Cleaning up {platform_folder}")
        # Traverse the directory tree and move all of the files to the root directory
        flatten_tree(os.path.join(build_type_dir, platform_folder))
    # Now move the symbols files to the symbols folder
    # Define the folder for symbols
    symbols_folder = os.path.join(build_type_dir, "symbols")
    os.mkdir(symbols_folder)
    # prep the symbols folder
    symbol_patterns = ["*_hvk*", "*_oss*"]

    # Loop through each pattern, find matching files, and move them
    for pattern in symbol_patterns:
        symbol_archives = glob.glob(f"{build_type_dir}/**/{pattern}", recursive=True)
        for sym_file in symbol_archives:
            print(f"Moving {sym_file} to {symbols_folder}")
            shutil.move(sym_file, symbols_folder)

def gather_build_info(build_type_info, installers, config):
    download_root = f"{config.download_root}/{build_type_info['build_type_folder']}"
    downloads = {}
    for file_key, (platform_folder, filename) in installers.items():
        path = Path(build_type_info["build_type_fullpath"]) / platform_folder / filename
        if not path.is_file() or path.stat().st_size == 0:
            raise ValueError(f"Expected a nonempty installer or archive at {path}")
        grid, variant, _ = file_key.split("-")
        downloads[file_key] = {
            "file_download_URI": f"{download_root}/{platform_folder}/{filename}",
            "grid": grid,
            "variant": variant,
            "fs_ver_mgr_platform": config.fs_version_mgr_platform[platform_folder],
            "md5": get_md5(path),
        }
    return downloads


def create_discord_message(build_info, config):
    separator = "-" * 103
    lines = [f"DOWNLOADS - {build_info['build_type']}", separator]
    downloads = build_info["downloadable_artifacts"]
    for platform_folder in config.supported_os_dirs:
        platform = config.platforms_printable[platform_folder]
        platform_lines = []
        for grid in ("SL", "OS"):
            for variant in ("avx", "regular"):
                artifact = downloads.get(f"{grid}-{variant}-{platform_folder}")
                if not artifact and build_info["build_type"] == "Nightly":
                    continue
                label = f"{platform} for {config.grids_printable[grid]}"
                platform_lines.append(config.variant_printable[variant])
                if artifact:
                    platform_lines.extend([label, artifact["file_download_URI"], "", f"MD5: {artifact['md5']}"])
                else:
                    platform_lines.append(f"{label} - NOT AVAILABLE")
                platform_lines.append("")
        if platform_lines:
            lines.extend(["", platform, *platform_lines, separator])
    return "\n".join(lines) + "\n"


def update_fs_version_mgr(build_info, build_variables, secret_key):
    import requests

    print(f"Updating Firestorm Version Manager for build_type {build_info['build_type']}")

    secret_for_api = generate_secret(secret_key)  
    build_type = build_info["build_type"].lower()
    version = build_variables["version"]
    build_number = build_variables["build_number"]

    for file_key in build_info["downloadable_artifacts"]:
        try:
            download_link = build_info["downloadable_artifacts"][file_key]["file_download_URI"]
            md5_checksum = build_info["downloadable_artifacts"][file_key]["md5"]
            grid = build_info["downloadable_artifacts"][file_key]["grid"].lower()
            build_variant = build_info["downloadable_artifacts"][file_key]["variant"].lower()
            os_name = build_info["downloadable_artifacts"][file_key]["fs_ver_mgr_platform"]
        except KeyError:
            print(f"Error: Could not find downloadable artifacts for {file_key}")
            continue

        payload = {
            "viewer_channel": build_type,
            "grid_type": grid,
            "operating_system": os_name,
            "build_type": build_variant, # on the webservice variant is known as build_type.
            "viewer_version": version,
            "build_number": int(build_number),
            "download_link": download_link,
            "md5_checksum": md5_checksum
        }
        print(f"Payload (without secret): {payload}")
        payload["secret"] = secret_for_api

        # Make the API call
        url = "https://www.firestormviewer.org/set-fs-vrsns-jsn/"
        headers = {"Content-Type": "application/json"}

        response = None  # Initialize response to None

        try:
            response = requests.post(url, json=payload, headers=headers)
            
            # Manually check for status code instead of raising an exception
            if response.status_code == 200:
                response_data = response.json()
                result = response_data.get('result')
                message = response_data.get('message')

                if result == 'success':
                    print(f"Version manager updated successfully for {os_name} {build_variant}")
                else:
                    print(f"Error updating version manager: {message}")
            else:
                print(f"Unexpected status code received: {response.status_code}")
                print(f"Response body: {response.text}")

        except requests.exceptions.RequestException as e:
            print(f"API request failed: {e}")
            
            # Additional error handling
            if response and response.status_code == 403:
                print("Status Code:", response.status_code)
                print("Response Headers:", response.headers)
                print("Response Body:", response.text)

        except ValueError:
            print("API response is not valid JSON")

def split_discord_text_on_separator(discord_text, max_length=2000, separator=None):
    if separator is None:
        separator = "-" * 103  

    # Split the text on the separator lines
    chunks = discord_text.split(separator + '\n')

    messages = []

    for index, chunk in enumerate(chunks):
        # Strip leading/trailing whitespace
        chunk = chunk.strip('\n')

        # Re-add the separator to the end of each chunk except the last one
        if index < len(chunks) - 1:
            chunk += '\n' + separator

        # Split the chunk further if it exceeds max_length
        while len(chunk) > max_length:
            # Find the last newline before max_length
            split_point = chunk.rfind('\n', 0, max_length)
            if split_point == -1 or split_point == 0:
                # Can't find a newline, split at max_length
                split_point = max_length

            part = chunk[:split_point].rstrip('\n')
            messages.append(part)
            chunk = chunk[split_point:].lstrip('\n')

        if chunk:
            messages.append(chunk)

    return messages

def prepare(path, config, build):
    build_info, installers = unpack_artifacts(path, config, build["release_type"])
    restructure_folders(build_info)
    downloads = gather_build_info(build_info, installers, config)
    # The upload copies only the channel folder. Keep publication data alongside it.
    with (path / MANIFEST_NAME).open("x", encoding="utf-8") as stream:
        json.dump({"build": build, "downloadable_artifacts": downloads}, stream, indent=2)


def post_discord(hook, discord_text):
    import requests
    from discord_webhook import DiscordWebhook

    webhook = DiscordWebhook(url=hook)
    for message in split_discord_text_on_separator(discord_text):
        webhook.set_content(content=message)
        try:
            response = webhook.execute()
        except requests.exceptions.RequestException:
            raise ValueError("Discord webhook request failed") from None
        if not response.ok:
            raise ValueError(f"Discord webhook returned HTTP {response.status_code}")


def publish(path, config, build):
    manifest = json.loads((path / MANIFEST_NAME).read_text(encoding="utf-8"))
    if manifest["build"] != build or not manifest["downloadable_artifacts"]:
        raise ValueError("Deployment manifest does not match the requested build")
    hook = os.environ.get("FS_BUILD_WEBHOOK_URL")
    secret_key = os.environ.get("FS_VERSION_MGR_KEY")
    if not hook or not secret_key:
        raise ValueError("Set FS_BUILD_WEBHOOK_URL and FS_VERSION_MGR_KEY to publish a deployment")
    build_info = {"build_type": build["release_type"],
                  "downloadable_artifacts": manifest["downloadable_artifacts"]}
    update_fs_version_mgr(build_info, build, secret_key)
    discord_text = create_discord_message(build_info, config)
    post_discord(hook, discord_text)
    print(discord_text)


def main(argv=None):
    parser = argparse.ArgumentParser(description="Prepare viewer downloads or publish their links after upload.")
    phases = parser.add_mutually_exclusive_group(required=True)
    phases.add_argument("--prepare", action="store_true", help="stage the files and write the deployment manifest")
    phases.add_argument("--publish", action="store_true", help="publish the uploaded files from the manifest")
    parser.add_argument("path_to_directory", type=Path, help="directory containing the staged viewer artifacts")
    args = parser.parse_args(argv)

    try:
        config = BuildConfig(Path(__file__).with_name("build_config.json"))
        phase = prepare if args.prepare else publish
        phase(args.path_to_directory, config, get_build_variables())
    except (OSError, ValueError, KeyError, zipfile.BadZipFile) as error:
        print(f"Deployment failed: {error}", file=sys.stderr)
        return 1
    return 0

if __name__ == '__main__':
    sys.exit(main())
