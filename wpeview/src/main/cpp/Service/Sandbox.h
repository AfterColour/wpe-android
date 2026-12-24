/**
 * Copyright (C) 2026 AfterColour Studios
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

// The sandbox of the web processes. A page that takes over its process, through a bug of the engine, has the rights of
// that process, which on Android are those of the whole app: a service with android:isolatedProcess has less, but it
// cannot use the GPU nor the video decoders either. So the process gives its rights up by itself, for good, before it
// loads any page: the kernel (seccomp) refuses it to open or change files, to use the network, to start programs and to
// touch other processes. What it still needs to open, it asks the app's process for (see Runtime/FileBroker.h).
namespace Sandbox {
// Enters the sandbox, with all threads of the process. Ends the process if that is not possible.
void enter(int brokerSocket);
} // namespace Sandbox
