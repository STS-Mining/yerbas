// Distributed under the MIT software license, see COPYING.
#ifndef AUSTRABYTE_WINDOWS_SECRET_INPUT_H
#define AUSTRABYTE_WINDOWS_SECRET_INPUT_H

#include "austrabyte_windows_locked_memory.h"
#include <cstddef>
#include <new>

// Initial, isolated console-input primitive. Only a non-inheritable local
// console input handle with a single reader is supported. No argv, env,
// redirected pipe, GUI, wallet or daemon integration in this gate.
// Dedicated locked/excluded memory is required here. Process-wide dump
// protection and console-control lifecycle handling remain production gates.
namespace AustrabyteWindowsSecret {
namespace W = AustrabyteWindows;
namespace M = AustrabyteWindowsMemory;
constexpr size_t MIN_BYTES = 12;
constexpr size_t MAX_BYTES = 1024;

class ConsoleInput;

class SecretBytes {
    friend class ConsoleInput;
    M::LockedRegion storage_{MAX_BYTES};
    char* Writable() noexcept { return static_cast<char*>(storage_.Data()); }
    size_t size_ = 0;
public:
    SecretBytes() = default;
    SecretBytes(const SecretBytes&) = delete;
    SecretBytes& operator=(const SecretBytes&) = delete;
    ~SecretBytes() { Clear(); }
    void Clear() noexcept
    {
        storage_.Clear();
        size_ = 0;
    }
    bool Ready() const noexcept { return storage_.Ready(); }
    const char* Data() const noexcept { return static_cast<const char*>(storage_.Data()); }
    size_t Size() const noexcept { return size_; }
};

class ConsoleInput {
    HANDLE input_;
    DWORD saved_ = 0;
    bool active_ = false;

    struct Workspace {
        wchar_t text[MAX_BYTES]{};
        INPUT_RECORD event{};
    };

    static bool IsLow(wchar_t c) noexcept { return c >= 0xdc00 && c <= 0xdfff; }
    static bool IsHigh(wchar_t c) noexcept { return c >= 0xd800 && c <= 0xdbff; }

    bool ReadCore(SecretBytes& output, DWORD timeout) noexcept
    {
        M::LockedRegion storage(sizeof(Workspace));
        if (!storage.Ready()) return false;
        auto* workspace = ::new (storage.Data()) Workspace{};
        const bool read = ReadEvents(output, *workspace, timeout);
        workspace->~Workspace();
        const bool closed = storage.Close();
        return read && closed;
    }

    bool ReadEvents(SecretBytes& output, Workspace& workspace, DWORD timeout) noexcept
    {
        auto& text = workspace.text;
        size_t used = 0;
        const ULONGLONG started = ::GetTickCount64();
        for (;;) {
            const ULONGLONG elapsed = ::GetTickCount64() - started;
            if (elapsed >= timeout) return false;
            if (::WaitForSingleObject(input_, timeout - static_cast<DWORD>(elapsed)) != WAIT_OBJECT_0)
                return false;
            auto& event = workspace.event;
            ::SecureZeroMemory(&event, sizeof(event));
            DWORD count = 0;
            if (!::ReadConsoleInputW(input_, &event, 1, &count) || count != 1)
                return false;
            if (event.EventType != KEY_EVENT || !event.Event.KeyEvent.bKeyDown)
                continue;
            const auto& key = event.Event.KeyEvent;
            const auto& value = key.uChar.UnicodeChar;
            const bool ctrl = (key.dwControlKeyState & (LEFT_CTRL_PRESSED | RIGHT_CTRL_PRESSED)) != 0;
            if (key.wVirtualKeyCode == VK_ESCAPE || key.wVirtualKeyCode == VK_CANCEL ||
                (ctrl && key.wVirtualKeyCode == 'C') || value == 3)
                return false;
            if (value == L'\r' || (key.wVirtualKeyCode == VK_RETURN && value == L'\n')) {
                if (used == 0) return false;
                const int length = ::WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
                    text, static_cast<int>(used), nullptr, 0, nullptr, nullptr);
                if (length < static_cast<int>(MIN_BYTES) || length > static_cast<int>(MAX_BYTES))
                    return false;
                if (::WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text,
                        static_cast<int>(used), output.Writable(), length, nullptr, nullptr) != length)
                    return false;
                for (int i = 0; i < length; ++i) {
                    const auto byte = static_cast<unsigned char>(output.Writable()[i]);
                    if (byte < 32 || byte == 127) return false;
                }
                output.size_ = static_cast<size_t>(length);
                return true;
            }
            if (key.wVirtualKeyCode == VK_BACK || value == L'\b') {
                for (WORD repeat = 0; repeat < key.wRepeatCount && used != 0; ++repeat) {
                    const bool pair = used >= 2 && IsLow(text[used - 1]) &&
                        IsHigh(text[used - 2]);
                    const size_t removed = pair ? 2 : 1;
                    used -= removed;
                    ::SecureZeroMemory(text + used, removed * sizeof(wchar_t));
                }
                continue;
            }
            // Non-character function/modifier keys do not enter the secret.
            if (value == 0) continue;
            if (value < 32 || value == 127 || key.wRepeatCount == 0 ||
                static_cast<size_t>(key.wRepeatCount) > MAX_BYTES - used)
                return false;
            for (WORD repeat = 0; repeat < key.wRepeatCount; ++repeat)
                text[used++] = value;
        }
    }

public:
    explicit ConsoleInput(HANDLE input) noexcept : input_(input)
    {
        DWORD events = 0;
        if (!input_ || input_ == INVALID_HANDLE_VALUE || !W::NonInheritable(input_) ||
            ::GetFileType(input_) != FILE_TYPE_CHAR ||
            !::GetConsoleMode(input_, &saved_) || !::GetNumberOfConsoleInputEvents(input_, &events))
            return;
        // Use Unicode input events instead of line editing or automatic
        // echo. Ctrl+C is handled as an input event in this mode.
        const DWORD disabled = ENABLE_ECHO_INPUT | ENABLE_LINE_INPUT |
            ENABLE_PROCESSED_INPUT | ENABLE_QUICK_EDIT_MODE | ENABLE_MOUSE_INPUT |
            ENABLE_WINDOW_INPUT | ENABLE_VIRTUAL_TERMINAL_INPUT;
        const DWORD mode = (saved_ & ~disabled) | ENABLE_EXTENDED_FLAGS;
        if (!::SetConsoleMode(input_, mode)) return;
        active_ = true;
        if (!::FlushConsoleInputBuffer(input_)) Restore();
    }
    ConsoleInput(const ConsoleInput&) = delete;
    ConsoleInput& operator=(const ConsoleInput&) = delete;
    ~ConsoleInput() { if (active_) Restore(); }

    bool Active() const noexcept { return active_; }

    bool Restore() noexcept
    {
        if (!active_) return true;
        // Discard pending secret events before restoring normal echo.
        // Attempt restoration even when flushing fails.
        const bool flushed = ::FlushConsoleInputBuffer(input_) != FALSE;
        if (!::SetConsoleMode(input_, saved_)) return false;
        active_ = false;
        return flushed;
    }

    bool Read(SecretBytes& output, DWORD timeout = 120000) noexcept
    {
        output.Clear();
        if (!active_) return false;
        const bool read = output.Ready() && ReadCore(output, timeout);
        const bool restored = Restore();
        if (!read || !restored) {
            output.Clear();
            return false;
        }
        return true;
    }
};
}
#endif
