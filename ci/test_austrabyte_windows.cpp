// Distributed under the MIT software license, see COPYING.
#include "austrabyte_windows.h"
#include <iostream>
#include <stdexcept>

namespace W = AustrabyteWindows;
static_assert(sizeof(void*) == 8, "The Windows development gate requires a native 64-bit build");
#if !defined(_M_X64) && !defined(__x86_64__)
#error The Windows development gate requires x86-64
#endif

void Require(bool value, const char* message)
{
    if (!value) throw std::runtime_error(std::string(message) + " (Win32 error " +
                                        std::to_string(::GetLastError()) + ")");
}

W::Handle LaunchChild(const std::wstring& suffix)
{
    std::vector<wchar_t> path(32768);
    const DWORD length = ::GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    Require(length != 0 && length < path.size(), "resolve native test executable");
    const std::wstring exe(path.data(), length);
    const std::wstring command = L"\"" + exe + L"\" --client " + suffix;
    std::vector<wchar_t> mutableCommand(command.begin(), command.end());
    mutableCommand.push_back(L'\0');
    STARTUPINFOW startup{};
    startup.cb = static_cast<DWORD>(sizeof(startup));
    PROCESS_INFORMATION process{};
    Require(::CreateProcessW(exe.c_str(), mutableCommand.data(), nullptr, nullptr, FALSE, 0,
        nullptr, nullptr, &startup, &process) != FALSE, "start same-user child");
    W::Handle thread(process.hThread);
    return W::Handle(process.hProcess);
}

int wmain(int argc, wchar_t** argv)
{
    try {
        if (argc == 3 && std::wstring(argv[1]) == L"--client") {
            auto client = W::ConnectOwner(argv[2]);
            Require(static_cast<bool>(client) && W::NonInheritable(client.Get()), "client authentication");
            char value = 0;
            Require(W::WriteByte(client.Get(), 'x'), "client send");
            Require(W::ReadByte(client.Get(), value) && value == 'y', "client reply");
            return 0;
        }
        Require(argc == 1, "unexpected test arguments");
        const auto owner = W::ProcessSid();
        Require(!owner.empty(), "current user SID");
        Require(!W::OwnerOnly(INVALID_HANDLE_VALUE, owner), "invalid handle authenticated");
        Require(!W::CreatePrivate(L"..\\elsewhere"), "invalid pipe suffix accepted");
        Require(!W::OpenOwnerPipe(L"\\\\remote\\pipe\\anything"), "remote path accepted");
        const auto suffix = std::to_wstring(::GetCurrentProcessId()) + L"-" + std::to_wstring(::GetTickCount64());

        // A real child process must authenticate the pipe owner and the server
        // must independently authenticate the client's kernel token.
        {
            auto server = W::CreatePrivate(suffix);
            Require(static_cast<bool>(server), "create private pipe");
            Require(W::NonInheritable(server.Get()) && W::OwnerOnly(server.Get(), owner),
                    "owner-only non-inheritable server");
            Require(!W::CreatePrivate(suffix), "duplicate pipe instance allowed");
            W::Sid other(SECURITY_MAX_SID_SIZE);
            DWORD size = static_cast<DWORD>(other.size());
            Require(::CreateWellKnownSid(WinWorldSid, nullptr, other.data(), &size) != FALSE,
                    "construct non-owner test SID");
            Require(!W::OwnerOnly(server.Get(), other), "different owner accepted");

            auto child = LaunchChild(suffix);
            Require(W::AcceptOwner(server.Get()), "authenticate child");
            char value = 0;
            Require(W::ReadByte(server.Get(), value) && value == 'x', "server received wrong byte");
            Require(W::WriteByte(server.Get(), 'y'), "server reply");
            Require(::WaitForSingleObject(child.Get(), 20000) == WAIT_OBJECT_0, "child timed out");
            DWORD status = 1;
            Require(::GetExitCodeProcess(child.Get(), &status) != FALSE && status == 0, "child failed");
            Require(!W::WriteByte(server.Get(), 'z'), "write to closed peer succeeded");
        }

        // The default named-pipe descriptor is broader than our one-user
        // policy. An endpoint with that descriptor must not be trusted.
        {
            const auto name = suffix + L"-broad";
            W::Handle broad(::CreateNamedPipeW(W::Endpoint(name).c_str(),
                PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE,
                PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
                1, 4096, 4096, 0, nullptr));
            Require(static_cast<bool>(broad), "create broad-DACL fixture");
            Require(!W::OwnerOnly(broad.Get(), owner), "broad-DACL server authenticated");
            Require(!W::OpenOwnerPipe(name), "client trusted broad-DACL pipe");
        }

        // An anonymous security context must be rejected even when the
        // process opening the fixture has the same user's DACL rights.
        {
            const auto name = suffix + L"-anonymous";
            auto server = W::CreatePrivate(name);
            Require(static_cast<bool>(server), "create anonymous-client fixture");
            W::Handle anonymous(::CreateFileW(W::Endpoint(name).c_str(), GENERIC_READ | GENERIC_WRITE,
                0, nullptr, OPEN_EXISTING, SECURITY_SQOS_PRESENT | SECURITY_ANONYMOUS, nullptr));
            Require(static_cast<bool>(anonymous), "open anonymous-client fixture");
            Require(W::WriteByte(anonymous.Get(), 'A'), "send non-secret anonymous handshake");
            Require(!W::AcceptOwner(server.Get()), "anonymous client authenticated");
            HANDLE unexpected = nullptr;
            const BOOL impersonating = ::OpenThreadToken(::GetCurrentThread(), TOKEN_QUERY, TRUE, &unexpected);
            W::Handle token(unexpected);
            Require(!impersonating && ::GetLastError() == ERROR_NO_TOKEN, "server retained impersonation context");
        }
        std::cout << "AUSTRABYTE_WINDOWS_TRANSPORT=1\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
