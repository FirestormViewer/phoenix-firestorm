/**
 * @file   llviewerwindowlistener.cpp
 * @author Nat Goodspeed
 * @date   2009-06-30
 * @brief  Implementation for llviewerwindowlistener.
 *
 * $LicenseInfo:firstyear=2009&license=viewerlgpl$
 * Second Life Viewer Source Code
 * Copyright (C) 2010, Linden Research, Inc.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation;
 * version 2.1 of the License only.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
 *
 * Linden Research, Inc., 945 Battery Street, San Francisco, CA  94111  USA
 * $/LicenseInfo$
 */

// Precompiled header
#include "llviewerprecompiledheaders.h"
// associated header
#include "llviewerwindowlistener.h"
// STL headers
#include <map>
// std headers
// external library headers
// other Linden headers
#include "llviewerwindow.h"
#include "llviewercamera.h" // <Kitely/>

LLViewerWindowListener::LLViewerWindowListener(LLViewerWindow* llviewerwindow):
    LLEventAPI("LLViewerWindow",
               "LLViewerWindow listener to (e.g.) save a screenshot"),
    mViewerWindow(llviewerwindow)
{
    // add() every method we want to be able to invoke via this event API.
    LLSD saveSnapshotArgs;
    saveSnapshotArgs["filename"] = LLSD::String();
    saveSnapshotArgs["reply"] = LLSD::String();
    // The following are optional, so don't build them into required prototype.
//  saveSnapshotArgs["width"] = LLSD::Integer();
//  saveSnapshotArgs["height"] = LLSD::Integer();
//  saveSnapshotArgs["showui"] = LLSD::Boolean();
//  saveSnapshotArgs["showhud"] = LLSD::Boolean();
//  saveSnapshotArgs["rebuild"] = LLSD::Boolean();
//  saveSnapshotArgs["type"] = LLSD::String();
    add("saveSnapshot",
        "Save screenshot: [\"filename\"], [\"width\"], [\"height\"], [\"showui\"], [\"showhud\"], [\"rebuild\"], [\"type\"]\n"
        // <Kitely>
        //"type: \"COLOR\", \"DEPTH\"\n"
        "type: \"COLOR\", \"DEPTH\", \"DEPTH24\"\n"
        "A depth image stores each pixel's distance from the camera, along the camera's direction. The\n"
        "values go from the near plane (0) to the far plane (the highest value). DEPTH stores each\n"
        "distance in 8 bits, as a gray image. DEPTH24 stores it in 24 bits: the red channel has the\n"
        "highest 8 bits, and the blue channel has the lowest.\n"
        "The file name's extension sets the format: .png, .jpg or .jpeg. Any other name saves a BMP.\n"
        "Don't save a depth image as a JPEG, because JPEG changes the values.\n"
        // </Kitely>
        "Post on [\"reply\"] an event containing [\"ok\"]"
        // <Kitely>
        ".\n"
        "If showui is false, then the reply also has [\"fov\"]: the image's vertical field of view,\n"
        "in radians. An image with a different aspect ratio from the window shows the middle of the\n"
        "window's view, cropped to the image's aspect ratio.",
        // </Kitely>
        &LLViewerWindowListener::saveSnapshot,
        saveSnapshotArgs);
    add("requestReshape",
        "Resize the window: [\"w\"], [\"h\"]",
        &LLViewerWindowListener::requestReshape);
}

void LLViewerWindowListener::saveSnapshot(const LLSD& event) const
{
    typedef std::map<LLSD::String, LLSnapshotModel::ESnapshotLayerType> TypeMap;
    TypeMap types;
#define tp(name) types[#name] = LLSnapshotModel::SNAPSHOT_TYPE_##name
    tp(COLOR);
    tp(DEPTH);
    tp(DEPTH24); // <Kitely/>
#undef  tp
    // Our add() call should ensure that the incoming LLSD does in fact
    // contain our required arguments. Deal with the optional ones.
    S32 width (mViewerWindow->getWindowWidthRaw());
    S32 height(mViewerWindow->getWindowHeightRaw());
    if (event.has("width"))
        width = event["width"].asInteger();
    if (event.has("height"))
        height = event["height"].asInteger();
    // showui defaults to true, requiring special treatment
    bool showui = true;
    if (event.has("showui"))
        showui = event["showui"].asBoolean();
    bool showhud = true;
    if (event.has("showhud"))
        showhud = event["showhud"].asBoolean();
    bool rebuild(event["rebuild"]); // defaults to false
    LLSnapshotModel::ESnapshotLayerType type(LLSnapshotModel::SNAPSHOT_TYPE_COLOR);
    if (event.has("type"))
    {
        TypeMap::const_iterator found = types.find(event["type"]);
        if (found == types.end())
        {
            // <Kitely> Reply with an error, instead of closing the viewer
            //LL_ERRS("LLViewerWindowListener") << "LLViewerWindowListener::saveSnapshot(): "
            //                                  << "unrecognized type " << event["type"] << LL_ENDL;
            LL_WARNS("LLViewerWindowListener") << "LLViewerWindowListener::saveSnapshot(): "
                                               << "unrecognized image type " << event["type"] << LL_ENDL;
            sendReply(llsd::map("ok", false, "error", "unrecognized image type " + event["type"].asString()), event);
            // </Kitely>
            return;
        }
        type = found->second;
    }
    // <Kitely>
    LLSnapshotModel::ESnapshotFormat format(LLSnapshotModel::SNAPSHOT_FORMAT_BMP);
    std::string extension = gDirUtilp->getExtension(event["filename"]);
    if (extension == "png")
    {
        format = LLSnapshotModel::SNAPSHOT_FORMAT_PNG;
    }
    else if (extension == "jpg" || extension == "jpeg")
    {
        format = LLSnapshotModel::SNAPSHOT_FORMAT_JPEG;
    }
    //bool ok = mViewerWindow->saveSnapshot(event["filename"], width, height, showui, showhud, rebuild, true /*L$ Balance*/, type);
    bool ok = mViewerWindow->saveSnapshot(event["filename"], width, height, showui, showhud, rebuild, true /*L$ Balance*/, type, format);
    // </Kitely>
    // <Kitely> Report the image's vertical field of view. Without the UI, the image shows the
    // middle of the window's view, cropped to the image's aspect ratio. So an image with a wider
    // aspect ratio than the window shows less of the view's height. With the UI, the camera's view
    // covers only the world's part of the window, and not the whole image. So we report the field
    // of view only for an image without the UI.
    //sendReply(LLSDMap("ok", ok), event);
    LLSD reply = LLSDMap("ok", ok);
    if (ok && !showui)
    {
        F32 fov = LLViewerCamera::getInstance()->getView();
        F32 window_aspect = (F32)mViewerWindow->getWindowWidthRaw() / (F32)mViewerWindow->getWindowHeightRaw();
        F32 image_aspect = (F32)width / (F32)height;
        if (image_aspect > window_aspect)
        {
            fov = 2.f * atanf(tanf(fov * 0.5f) * window_aspect / image_aspect);
        }
        reply["fov"] = fov;
    }
    sendReply(reply, event);
    // </Kitely>
}

void LLViewerWindowListener::requestReshape(LLSD const & event_data) const
{
    if(event_data.has("w") && event_data.has("h"))
    {
        mViewerWindow->reshape(event_data["w"].asInteger(), event_data["h"].asInteger());
    }
}
