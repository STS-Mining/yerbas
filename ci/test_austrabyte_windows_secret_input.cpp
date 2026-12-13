// Distributed under the MIT software license, see COPYING.
#include "austrabyte_windows_secret_input.h"
#include <cstring>
#include <psapi.h>
#include <type_traits>
#include <iostream>
#include <stdexcept>

namespace S = AustrabyteWindowsSecret;
namespace W = AustrabyteWindows;
namespace M = AustrabyteWindowsMemory;
static_assert(sizeof(void*) == 8, "Native Windows x64 console gate required");

void Require(bool ok, const char* message)
{
    if (!ok) throw std::runtime_error(std::string(message) + " (Win32 error " +
        std::to_string(::GetLastError()) + ")");
}

void RequireLocked(const void* address)
{
    Require(address != nullptr, "protected region unavailable");
    MEMORY_BASIC_INFORMATION memory{};
    Require(::VirtualQuery(address, &memory, sizeof(memory)) == sizeof(memory) &&
        memory.State == MEM_COMMIT && memory.Protect == PAGE_READWRITE,
        "protected region is not committed read/write memory");
    PSAPI_WORKING_SET_EX_INFORMATION working{};
    working.VirtualAddress = const_cast<void*>(address);
    Require(::QueryWorkingSetEx(::GetCurrentProcess(), &working, static_cast<DWORD>(sizeof(working))) != FALSE &&
        working.VirtualAttributes.Valid && working.VirtualAttributes.Locked,
        "protected memory is not locked in working set");
}

void MemoryCases()
{
    static_assert(!std::is_copy_constructible<M::LockedRegion>::value &&
        !std::is_move_constructible<M::LockedRegion>::value, "protected region must not be copied or moved");
    M::LockedRegion empty(0), oversized(M::MAX_REGION + 1);
    Require(!empty.Ready() && !oversized.Ready(), "invalid protected allocation size accepted");
    M::LockedRegion region(4097);
    Require(region.Ready() && region.Capacity() >= 4097 && region.Capacity() <= M::MAX_REGION,
        "bounded protected allocation failed");
    auto* bytes = static_cast<unsigned char*>(region.Data());
    SYSTEM_INFO system{};
    ::GetSystemInfo(&system);
    for (size_t offset = 0; offset < region.Capacity(); offset += system.dwPageSize)
        RequireLocked(bytes + offset);
    std::memset(bytes, 0x5a, region.Capacity());
    region.Clear();
    for (size_t i = 0; i < region.Capacity(); ++i)
        Require(bytes[i] == 0, "protected memory clear failed");
    RequireLocked(bytes);
    const void* released = region.Data();
    Require(region.Close() && !region.Ready() && region.Close(), "protected memory release failed");
    MEMORY_BASIC_INFORMATION memory{};
    Require(::VirtualQuery(released, &memory, sizeof(memory)) == sizeof(memory) &&
        memory.State == MEM_FREE, "protected address was not released");
    std::cout << "AUSTRABYTE_WINDOWS_LOCKED_MEMORY=1\n";
}

INPUT_RECORD Key(wchar_t value, WORD code = 0, WORD repeat = 1, DWORD modifiers = 0)
{
    INPUT_RECORD event{};
    event.EventType = KEY_EVENT;
    auto& key = event.Event.KeyEvent;
    key.bKeyDown = TRUE;
    key.wRepeatCount = repeat;
    key.wVirtualKeyCode = code;
    key.uChar.UnicodeChar = value;
    key.dwControlKeyState = modifiers;
    return event;
}

std::vector<INPUT_RECORD> Text(const wchar_t* text)
{
    std::vector<INPUT_RECORD> events;
    while (*text) events.push_back(Key(*text++));
    return events;
}

void Queue(HANDLE input, const std::vector<INPUT_RECORD>& events)
{
    DWORD written = 0;
    Require(::WriteConsoleInputW(input, events.data(), static_cast<DWORD>(events.size()), &written) != FALSE &&
        written == events.size(), "queue synthetic console input");
}

DWORD Mode(HANDLE input)
{
    DWORD mode = 0;
    Require(::GetConsoleMode(input, &mode) != FALSE, "read actual console mode");
    return mode;
}

void Case(HANDLE input, const std::vector<INPUT_RECORD>& events,
    bool success, const char* expected = nullptr, DWORD timeout = 5000)
{
    const DWORD saved = Mode(input);
    S::SecretBytes secret;
    Require(secret.Ready(), "protected secret allocation failed");
    RequireLocked(secret.Data());
    {
        S::ConsoleInput console(input);
        Require(console.Active(), "activate hidden console input");
        const DWORD active = Mode(input);
        Require((active & (ENABLE_ECHO_INPUT | ENABLE_LINE_INPUT | ENABLE_PROCESSED_INPUT)) == 0,
            "console echo or line processing remains enabled");
        if (!events.empty()) Queue(input, events);
        Require(console.Read(secret, timeout) == success, "unexpected console input outcome");
        Require(!console.Active(), "console mode was not restored");
        Require(Mode(input) == saved, "console mode changed after secret read");
    }
    if (success) {
        Require(expected && secret.Size() == std::strlen(expected) &&
            std::memcmp(secret.Data(), expected, secret.Size()) == 0, "secret bytes changed");
    } else {
        Require(secret.Size() == 0, "failed input exposed a partial secret");
    }
    secret.Clear();
    Require(secret.Size() == 0, "secret size not cleared");
    for (size_t i = 0; i < S::MAX_BYTES; ++i)
        Require(secret.Data()[i] == 0, "secret buffer not wiped");
}

int ConsoleChild()
{
    // Exit codes identify the failing fixture even when this disposable
    // console is hidden on the CI worker. No secret is written to output.
    int stage = 10;
    try {
        W::Handle input(::CreateFileW(L"CONIN$", GENERIC_READ | GENERIC_WRITE,
            FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr));
        W::Handle output(::CreateFileW(L"CONOUT$", GENERIC_READ | GENERIC_WRITE,
            FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr));
        Require(static_cast<bool>(input) && static_cast<bool>(output), "open native test console");
        const DWORD mode = Mode(input.Get());
        {
            S::ConsoleInput rejected(output.Get());
            Require(!rejected.Active(), "console output accepted as input");
        }
        stage = 11;
        {
            S::ConsoleInput abandoned(input.Get());
            Require(abandoned.Active(), "activate abandoned guard");
        }
        Require(Mode(input.Get()) == mode, "destructor did not restore console mode");

        stage = 12;
        auto text = Text(L"synthetic-123");
        text.push_back(Key(L'\r', VK_RETURN));
        Case(input.Get(), text, true, "synthetic-123");

        stage = 13;
        text = Text(L"synthetic-");
        text.push_back(Key(static_cast<wchar_t>(0x00e9)));
        text.push_back(Key(L'x'));
        text.push_back(Key(L'\b', VK_BACK));
        text.push_back(Key(L'9'));
        text.push_back(Key(L'\r', VK_RETURN));
        Case(input.Get(), text, true, "synthetic-\xc3\xa9" "9");

        stage = 14;
        text = Text(L"too-short");
        text.push_back(Key(L'\r', VK_RETURN));
        Case(input.Get(), text, false);

        stage = 15;
        Case(input.Get(), {Key(L'x', 'X', 1025), Key(L'\r', VK_RETURN)}, false);

        stage = 16;
        text = Text(L"synthetic-123");
        text.push_back(Key(3, 'C', 1, LEFT_CTRL_PRESSED));
        text.push_back(Key(L'\r', VK_RETURN));
        Case(input.Get(), text, false);

        stage = 17;
        text = Text(L"synthetic-123");
        text.push_back(Key(static_cast<wchar_t>(0xd800)));
        text.push_back(Key(L'\r', VK_RETURN));
        Case(input.Get(), text, false);

        stage = 18;
        text = Text(L"synthetic-123");
        text.push_back(Key(127));
        text.push_back(Key(L'\r', VK_RETURN));
        Case(input.Get(), text, false);

        stage = 19;
        Case(input.Get(), {}, false, nullptr, 30);
        return 0;
    } catch (const std::exception&) {
        return stage;
    }
}

int wmain(int argc, wchar_t** argv)
{
    if (argc == 2 && std::wstring(argv[1]) == L"--console-test") return ConsoleChild();
    try {
        Require(argc == 1, "unexpected test arguments");
        MemoryCases();
        {
            S::ConsoleInput invalid(INVALID_HANDLE_VALUE);
            S::SecretBytes secret;
            Require(!invalid.Active() && !invalid.Read(secret), "invalid handle accepted");
            HANDLE rawRead = nullptr, rawWrite = nullptr;
            Require(::CreatePipe(&rawRead, &rawWrite, nullptr, 0) != FALSE, "create redirected input fixture");
            W::Handle read(rawRead), write(rawWrite);
            S::ConsoleInput redirected(read.Get());
            Require(!redirected.Active() && !redirected.Read(secret), "redirected input accepted");
        }
        std::vector<wchar_t> path(32768);
        const DWORD length = ::GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
        Require(length != 0 && length < path.size(), "resolve native test executable");
        const std::wstring exe(path.data(), length);
        const auto command = L"\"" + exe + L"\" --console-test";
        std::vector<wchar_t> mutableCommand(command.begin(), command.end());
        mutableCommand.push_back(L'\0');
        STARTUPINFOW startup{};
        startup.cb = static_cast<DWORD>(sizeof(startup));
        startup.dwFlags = STARTF_USESHOWWINDOW;
        startup.wShowWindow = SW_HIDE;
        PROCESS_INFORMATION process{};
        Require(::CreateProcessW(exe.c_str(), mutableCommand.data(), nullptr, nullptr,
            FALSE, CREATE_NEW_CONSOLE, nullptr, nullptr, &startup, &process) != FALSE,
            "start isolated native console test child");
        W::Handle child(process.hProcess), thread(process.hThread);
        if (::WaitForSingleObject(child.Get(), 30000) != WAIT_OBJECT_0) {
            ::TerminateProcess(child.Get(), 1);
            ::WaitForSingleObject(child.Get(), 5000);
            throw std::runtime_error("native console test child timed out");
        }
        DWORD status = 1;
        Require(::GetExitCodeProcess(child.Get(), &status) != FALSE, "read console test exit status");
        if (status != 0) throw std::runtime_error("native console fixture failed at stage " + std::to_string(status));
        std::cout << "AUSTRABYTE_WINDOWS_SECRET_INPUT=1\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
