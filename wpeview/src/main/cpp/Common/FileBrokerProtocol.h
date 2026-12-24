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

#include <climits>
#include <cstdint>

// What a web process in its sandbox (Service/Sandbox.h) asks the app's process (Runtime/FileBroker.h) for. A request is
// one packet: this struct with as much of the path as it has, the socket for the answer, and the folder a relative path
// starts from, if any. The answer is one packet too: an error number or 0, and the opened file.
namespace FileBrokerProtocol {
enum class Operation : uint32_t {
    Open,
    Access,
    ReadLink,
    Unlink,
};

struct Request {
    Operation operation;
    int32_t flags; // Those of open(), or the mode of access().
    uint32_t mode;
    char path[PATH_MAX];
};

struct Response {
    int32_t error;
    char link[PATH_MAX];
};
} // namespace FileBrokerProtocol
