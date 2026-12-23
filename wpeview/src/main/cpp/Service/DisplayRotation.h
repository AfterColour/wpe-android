/**
 * Copyright (C) 2026 Igalia S.L.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA
 */

#pragma once

// The camera frames of a page are turned to how the user holds the device, which the web process has to ask Android
// about. WebKit looks up wpe_android_runtime_get_display_rotation() for that.
namespace DisplayRotation {
// Finds what the call from WebKit needs, from the thread that runs the web process, before it starts: WebKit makes the
// call from a thread of GStreamer, which cannot find the classes of the app.
void initialize();
} // namespace DisplayRotation
