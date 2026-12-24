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

#include <string>
#include <vector>

// Opens files for the web processes, which cannot do so themselves (see Service/Sandbox.h). They get what they need of
// the system, the app's code and fonts, read only, and a folder of their own for temporary files. The files of the app,
// such as its cookies, passwords and history, stay out of their reach.
namespace FileBroker {
// Serves one more web process, on a thread of the broker. Returns the socket to give to that process, or -1.
int addProcess(const std::vector<std::string>& readablePaths, const std::string& writableFolder);
} // namespace FileBroker
