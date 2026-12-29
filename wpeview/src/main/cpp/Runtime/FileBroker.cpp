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

#include "FileBroker.h"

#include "FileBrokerProtocol.h"
#include "Logging.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <memory>
#include <optional>
#include <sys/epoll.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include <thread>
#include <unistd.h>

namespace {

using FileBrokerProtocol::Operation;
using FileBrokerProtocol::Request;
using FileBrokerProtocol::Response;

constexpr std::array SYSTEM_FOLDERS = {"/system/", "/system_ext/", "/product/", "/vendor/", "/odm/", "/apex/",
    // Those that makers add for their variants of Android.
    "/mi_ext/", "/cust/", "/oem/", "/prism/", "/optics/", "/hw_product/", "/my_product/", "/my_region/", "/my_stock/",
    "/my_heytap/", "/my_carrier/", "/my_company/", "/my_bigball/", "/my_engineering/", "/my_manifest/",
    // Fonts of themes.
    "/data/system/theme/fonts/", "/data/system/fonts/", "/data/app_fonts/", "/data/format_unclear/font/",
    "/linkerconfig/", "/data/fonts/", "/data/dalvik-cache/", "/data/resource-cache/", "/dev/__properties__/",
    "/sys/fs/selinux/policy_capabilities/", "/sys/devices/system/cpu/", "/sys/kernel/mm/transparent_hugepage/"};

constexpr std::array SYSTEM_FILES = {"/proc/cpuinfo", "/proc/meminfo", "/proc/stat", "/proc/version", "/proc/uptime",
    "/proc/vmstat", "/proc/zoneinfo", "/proc/filesystems", "/proc/sys/vm/overcommit_memory",
    "/proc/sys/vm/max_map_count", "/proc/sys/kernel/random/boot_id"};

// The process opens those of the graphics driver itself, before it enters the sandbox.
constexpr std::array DEVICES = {"/dev/null", "/dev/zero", "/dev/random", "/dev/urandom", "/dev/pvr_sync",
    // Graphics memory before /dev/dma_heap, and the driver between it and the GPU on chips of MediaTek.
    "/dev/ion", "/proc/ged"};
constexpr std::array DEVICE_PREFIXES = {"/dev/ashmem", "/dev/dri/", "/dev/dma_heap/", "/dev/goldfish_"};

// The files of /proc about the process itself. Among those left out is the one to its memory.
constexpr std::array OWN_PROCESS_FILES = {"/status", "/stat", "/statm", "/comm", "/cmdline", "/cgroup",
    "/oom_score_adj", "/schedstat", "/maps", "/smaps_rollup", "/auxv", "/limits"};

constexpr int WRITE_FLAGS = O_CREAT | O_EXCL | O_TRUNC | O_APPEND | O_TMPFILE;
constexpr int PLAIN_FLAGS = O_ACCMODE | O_PATH | O_DIRECTORY | O_NOFOLLOW | O_NONBLOCK;
constexpr int MAX_REFUSALS_IN_LOG = 40;

class UniqueFd {
public:
    explicit UniqueFd(int fd = -1)
        : m_fd(fd)
    {
    }
    UniqueFd(UniqueFd&& other) noexcept
        : m_fd(other.release())
    {
    }
    UniqueFd& operator=(UniqueFd&& other) noexcept
    {
        std::swap(m_fd, other.m_fd);
        return *this;
    }
    UniqueFd(const UniqueFd&) = delete;
    UniqueFd& operator=(const UniqueFd&) = delete;
    ~UniqueFd()
    {
        if (m_fd >= 0)
            close(m_fd);
    }

    int get() const
    {
        return m_fd;
    }
    explicit operator bool() const
    {
        return m_fd >= 0;
    }
    int release()
    {
        return std::exchange(m_fd, -1);
    }

private:
    int m_fd;
};

bool startsWith(const std::string& text, const std::string& prefix)
{
    return text.compare(0, prefix.size(), prefix) == 0;
}

template <typename List, typename Test> bool any(const List& list, Test test)
{
    return std::any_of(list.begin(), list.end(), test);
}

std::string pathOf(int fd)
{
    std::array<char, PATH_MAX> path;
    auto length = readlink(("/proc/self/fd/" + std::to_string(fd)).c_str(), path.data(), path.size());
    return length > 0 && static_cast<size_t>(length) < path.size() ? std::string(path.data(), length) : std::string();
}

// The path without ".", ".." and double slashes. The kernel may see other folders behind symbolic links, so this only
// decides whether to try: the path of what was opened is what counts.
std::string normalize(const std::string& path)
{
    std::vector<std::string> parts;
    size_t start = 0;
    while (start < path.size()) {
        auto end = std::min(path.find('/', start), path.size());
        auto part = path.substr(start, end - start);
        if (part == "..") {
            if (!parts.empty())
                parts.pop_back();
        } else if (!part.empty() && part != ".") {
            parts.push_back(std::move(part));
        }
        start = end + 1;
    }
    std::string result;
    for (const auto& part : parts)
        result += "/" + part;
    return result.empty() ? "/" : result;
}

// Names the files about the process by its number: /proc/self is this process here. The kernel also takes the number of
// any thread for that of a process, without a word of whose it is, and some graphics drivers read /proc/<thread>/comm.
std::string nameProcess(const std::string& path, pid_t pid)
{
    static const std::string proc = "/proc/";
    if (!startsWith(path, proc))
        return path;
    auto end = std::min(path.find('/', proc.size()), path.size());
    auto name = path.substr(proc.size(), end - proc.size());
    auto process = proc + std::to_string(pid);
    if (name == "self")
        return process + path.substr(end);
    bool isNumber = std::all_of(name.begin(), name.end(), [](char digit) { return digit >= '0' && digit <= '9'; });
    if (name.empty() || !isNumber || proc + name == process)
        return path;
    auto thread = process + "/task/" + name;
    return access(thread.c_str(), F_OK) ? path : thread + path.substr(end);
}

enum class Access {
    None,
    Read,
    Device,
    Write,
};

class Client {
public:
    Client(UniqueFd socket, const std::vector<std::string>& readablePaths, const std::string& writableFolder)
        : m_socket(std::move(socket))
    {
        for (const auto& path : readablePaths)
            addPath(m_readablePaths, path);
        addPath(m_writableFolders, writableFolder);
    }

    int socket() const
    {
        return m_socket.get();
    }

    // Answers one request. Returns false once the process is gone.
    bool serve();

private:
    // Keeps the path as it is written and as the kernel names it: /data/user/0 is another name of /data/data.
    static void addPath(std::vector<std::string>& paths, const std::string& path)
    {
        paths.push_back(path);
        std::array<char, PATH_MAX> resolved;
        if (realpath(path.c_str(), resolved.data()) && path != resolved.data())
            paths.emplace_back(resolved.data());
    }

    static bool isInside(const std::vector<std::string>& paths, const std::string& path, bool orSame)
    {
        return any(paths,
            [&](const std::string& allowed) { return startsWith(path, allowed + "/") || (orSame && path == allowed); });
    }

    Access accessTo(const std::string& path, pid_t pid) const;
    int answer(const Request&, int folder, pid_t, Response&, UniqueFd& file);
    int open(const std::string& path, int flags, mode_t, pid_t, UniqueFd& file) const;

    UniqueFd m_socket;
    std::vector<std::string> m_readablePaths;
    std::vector<std::string> m_writableFolders;
    int m_refusals {0};
};

Access Client::accessTo(const std::string& path, pid_t pid) const
{
    if (isInside(m_writableFolders, path, false))
        return Access::Write;
    if (isInside(m_readablePaths, path, true) || isInside(m_writableFolders, path, true))
        return Access::Read;
    if (any(SYSTEM_FOLDERS, [&](const char* folder) { return startsWith(path + "/", folder); }))
        return Access::Read;
    if (any(SYSTEM_FILES, [&](const char* file) { return path == file; }))
        return Access::Read;
    if (any(DEVICES, [&](const char* device) { return path == device; }))
        return Access::Device;
    if (any(DEVICE_PREFIXES, [&](const char* prefix) { return startsWith(path, prefix); }))
        return Access::Device;

    auto process = "/proc/" + std::to_string(pid);
    if (path == process + "/task")
        return Access::Read;
    if (startsWith(path, process + "/")) {
        auto file = path.substr(process.size());
        // The threads have the same files: /proc/<pid>/task/<tid>/<file>.
        if (startsWith(file, "/task/")) {
            auto end = file.find('/', strlen("/task/"));
            if (end == std::string::npos)
                return Access::Read;
            file = file.substr(end);
        }
        if (any(OWN_PROCESS_FILES, [&](const char* allowed) { return file == allowed; }))
            return Access::Read;
    }
    return Access::None;
}

int Client::open(const std::string& path, int flags, mode_t mode, pid_t pid, UniqueFd& file) const
{
    auto access = accessTo(path, pid);
    if (access == Access::None)
        return EACCES;
    if (access != Access::Write && (flags & WRITE_FLAGS & ~O_DIRECTORY))
        return EACCES;
    if (access == Access::Read && (flags & O_ACCMODE) != O_RDONLY)
        return EACCES;

    UniqueFd opened(::open(path.c_str(), (flags & (PLAIN_FLAGS | WRITE_FLAGS)) | O_CLOEXEC | O_NOCTTY, mode & 0600));
    if (!opened)
        return errno;

    // A symbolic link may lead elsewhere. The name of a file that was deleted, or never had a name, is of no use, but
    // only the folder of the process has such files.
    if (access == Access::Write) {
        if (!isInside(m_writableFolders, pathOf(opened.get()), false))
            return EACCES;
    } else if (accessTo(pathOf(opened.get()), pid) != access) {
        return EACCES;
    }
    file = std::move(opened);
    return 0;
}

int Client::answer(const Request& request, int folder, pid_t pid, Response& response, UniqueFd& file)
{
    std::string path = request.path;
    if (path.empty()) {
        // The process asks for the name of a file it has open.
        if (request.operation != Operation::ReadLink || folder < 0)
            return ENOENT;
        path = pathOf(folder);
        strlcpy(response.link, path.c_str(), sizeof(response.link));
        return 0;
    }
    if (path[0] != '/')
        path = (folder >= 0 ? pathOf(folder) : std::string()) + "/" + path;
    path = nameProcess(normalize(path), pid);

    int error = EACCES;
    switch (request.operation) {
    case Operation::Open:
        error = open(path, request.flags, request.mode, pid, file);
        break;
    case Operation::Access: {
        UniqueFd found;
        error = open(path, O_PATH, 0, pid, found);
        auto access = accessTo(path, pid);
        if (!error && (request.flags & W_OK) && access != Access::Write && access != Access::Device)
            error = EACCES;
        break;
    }
    case Operation::ReadLink: {
        UniqueFd link;
        error = open(path, O_PATH | O_NOFOLLOW, 0, pid, link);
        if (!error && readlinkat(link.get(), "", response.link, sizeof(response.link) - 1) < 0)
            error = errno == ENOENT ? EINVAL : errno;
        break;
    }
    case Operation::Unlink: {
        // The folder is opened first, so that what is deleted is in it.
        auto name = path.rfind('/');
        UniqueFd parent;
        if (accessTo(path, pid) != Access::Write)
            break;
        parent = UniqueFd(::open(path.substr(0, name).c_str(), O_PATH | O_DIRECTORY | O_CLOEXEC));
        if (!parent)
            error = errno;
        else if (isInside(m_writableFolders, pathOf(parent.get()), true))
            error = unlinkat(parent.get(), path.c_str() + name + 1, 0) ? errno : 0;
        break;
    }
    }

    if (error == EACCES && m_refusals < MAX_REFUSALS_IN_LOG) {
        m_refusals++;
        Logging::logDebug("FileBroker: refused %s to web process %d (operation %u, flags %x)", path.c_str(), pid,
            static_cast<unsigned>(request.operation), request.flags);
    }
    return error;
}

bool Client::serve()
{
    auto request = std::make_unique<Request>();
    alignas(cmsghdr) std::array<char, CMSG_SPACE(2 * sizeof(int)) + CMSG_SPACE(sizeof(ucred))> control;
    iovec data = {request.get(), sizeof(Request)};
    msghdr message = {};
    message.msg_iov = &data;
    message.msg_iovlen = 1;
    message.msg_control = control.data();
    message.msg_controllen = control.size();

    auto size = TEMP_FAILURE_RETRY(recvmsg(m_socket.get(), &message, MSG_CMSG_CLOEXEC | MSG_DONTWAIT));
    if (size <= 0)
        return size < 0 && errno == EAGAIN;

    UniqueFd answerSocket;
    UniqueFd folder;
    pid_t pid = 0;
    for (auto* header = CMSG_FIRSTHDR(&message); header; header = CMSG_NXTHDR(&message, header)) {
        if (header->cmsg_level != SOL_SOCKET)
            continue;
        if (header->cmsg_type == SCM_RIGHTS) {
            std::array<int, 2> fds = {-1, -1};
            memcpy(fds.data(), CMSG_DATA(header), std::min(sizeof(fds), header->cmsg_len - CMSG_LEN(0)));
            answerSocket = UniqueFd(fds[0]);
            folder = UniqueFd(fds[1]);
        } else if (header->cmsg_type == SCM_CREDENTIALS) {
            ucred credentials;
            memcpy(&credentials, CMSG_DATA(header), sizeof(credentials));
            pid = credentials.pid;
        }
    }
    constexpr auto pathOffset = static_cast<ssize_t>(offsetof(Request, path));
    if (!answerSocket || pid <= 0 || (message.msg_flags & (MSG_TRUNC | MSG_CTRUNC)) || size <= pathOffset
        || request->path[size - pathOffset - 1] != '\0')
        return true;

    auto response = std::make_unique<Response>();
    UniqueFd file;
    response->error = answer(*request, folder.get(), pid, *response, file);

    iovec answerData = {response.get(), offsetof(Response, link) + strlen(response->link) + 1};
    alignas(cmsghdr) std::array<char, CMSG_SPACE(sizeof(int))> answerControl = {};
    msghdr answerMessage = {};
    answerMessage.msg_iov = &answerData;
    answerMessage.msg_iovlen = 1;
    if (file) {
        answerMessage.msg_control = answerControl.data();
        answerMessage.msg_controllen = answerControl.size();
        auto* header = CMSG_FIRSTHDR(&answerMessage);
        header->cmsg_level = SOL_SOCKET;
        header->cmsg_type = SCM_RIGHTS;
        header->cmsg_len = CMSG_LEN(sizeof(int));
        int fd = file.get();
        memcpy(CMSG_DATA(header), &fd, sizeof(fd));
    }
    // The process chose this socket, so sending must not wait for it.
    (void)sendmsg(answerSocket.get(), &answerMessage, MSG_NOSIGNAL | MSG_DONTWAIT);
    return true;
}

void run(int epoll)
{
    pthread_setname_np(pthread_self(), "FileBroker");
    // Web processes stand still while they wait for an answer.
    setpriority(PRIO_PROCESS, 0, -8);
    while (true) {
        epoll_event event;
        if (TEMP_FAILURE_RETRY(epoll_wait(epoll, &event, 1, -1)) != 1)
            continue;
        auto* client = static_cast<Client*>(event.data.ptr);
        bool alive = !(event.events & EPOLLIN) ? !(event.events & (EPOLLHUP | EPOLLERR)) : client->serve();
        if (!alive) {
            epoll_ctl(epoll, EPOLL_CTL_DEL, client->socket(), nullptr);
            delete client;
        }
    }
}

int brokerEpoll()
{
    static const int epoll = [] {
        int fd = epoll_create1(EPOLL_CLOEXEC);
        if (fd >= 0)
            std::thread(run, fd).detach();
        return fd;
    }();
    return epoll;
}

} // namespace

int FileBroker::addProcess(const std::vector<std::string>& readablePaths, const std::string& writableFolder)
{
    std::array<int, 2> sockets;
    if (brokerEpoll() < 0 || socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, sockets.data())) {
        Logging::logError("FileBroker: cannot make a socket: error %d", errno);
        return -1;
    }
    UniqueFd ownSocket(sockets[0]);
    UniqueFd processSocket(sockets[1]);

    // The kernel tells which process a request comes from.
    int enabled = 1;
    if (setsockopt(ownSocket.get(), SOL_SOCKET, SO_PASSCRED, &enabled, sizeof(enabled)))
        return -1;

    auto client = std::make_unique<Client>(std::move(ownSocket), readablePaths, writableFolder);
    epoll_event event = {};
    event.events = EPOLLIN;
    event.data.ptr = client.get();
    if (epoll_ctl(brokerEpoll(), EPOLL_CTL_ADD, client->socket(), &event))
        return -1;
    client.release(); // NOLINT(bugprone-unused-return-value)
    return processSocket.release();
}
