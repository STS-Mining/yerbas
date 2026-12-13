// Distributed under the MIT software license, see COPYING.
#ifndef AUSTRABYTE_WINDOWS_LOCKED_MEMORY_H
#define AUSTRABYTE_WINDOWS_LOCKED_MEMORY_H

#include "austrabyte_windows.h"
#include <cstddef>
#include <cstring>

// Isolated secret-buffer protection. This does not disable every process
// dump, protect other allocations, or defend against privileged debuggers.
// WER exclusions cover registered regions in applicable error reports only.
namespace AustrabyteWindowsMemory {
constexpr size_t MAX_REGION = 16384;

class LockedRegion {
    using Register = HRESULT (WINAPI*)(const void*, DWORD);
    using Unregister = HRESULT (WINAPI*)(const void*);
    void* address_ = nullptr;
    size_t bytes_ = 0;
    Unregister unregister_ = nullptr;

    template<typename Function>
    static Function Resolve(HMODULE module, const char* name) noexcept
    {
        const FARPROC address = module ? ::GetProcAddress(module, name) : nullptr;
        Function function = nullptr;
        static_assert(sizeof(function) == sizeof(address), "Win32 function pointer size");
        // Avoid MSVC's unsafe function-pointer cast warning. The signatures
        // match the documented Kernel32 WER exports.
        std::memcpy(&function, &address, sizeof(function));
        return function;
    }

public:
    explicit LockedRegion(size_t requested) noexcept
    {
        if (!requested || requested > MAX_REGION) return;
        SYSTEM_INFO system{};
        ::GetSystemInfo(&system);
        const size_t page = system.dwPageSize;
        if (!page || page > MAX_REGION) return;
        const size_t rounded = ((requested + page - 1) / page) * page;
        if (rounded > MAX_REGION) return;

        const auto module = ::GetModuleHandleW(L"kernel32.dll");
        const auto registerBlock = Resolve<Register>(module, "WerRegisterExcludedMemoryBlock");
        const auto unregisterBlock = Resolve<Unregister>(module, "WerUnregisterExcludedMemoryBlock");
        if (!registerBlock || !unregisterBlock) return;
        void* memory = ::VirtualAlloc(nullptr, rounded, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        if (!memory) return;
        if (!::VirtualLock(memory, rounded)) {
            ::VirtualFree(memory, 0, MEM_RELEASE);
            return;
        }
        if (registerBlock(memory, static_cast<DWORD>(rounded)) != S_OK) {
            ::SecureZeroMemory(memory, rounded);
            ::VirtualUnlock(memory, rounded);
            ::VirtualFree(memory, 0, MEM_RELEASE);
            return;
        }
        address_ = memory;
        bytes_ = rounded;
        unregister_ = unregisterBlock;
    }

    LockedRegion(const LockedRegion&) = delete;
    LockedRegion& operator=(const LockedRegion&) = delete;
    LockedRegion(LockedRegion&&) = delete;
    LockedRegion& operator=(LockedRegion&&) = delete;
    ~LockedRegion() { Close(); }

    bool Ready() const noexcept { return address_ != nullptr; }
    void* Data() noexcept { return address_; }
    const void* Data() const noexcept { return address_; }
    size_t Capacity() const noexcept { return bytes_; }

    void Clear() noexcept
    {
        if (address_) ::SecureZeroMemory(address_, bytes_);
    }

    // Wipe while still locked and excluded. If unregistering fails, retain
    // the zeroed, locked region rather than freeing a still-registered
    // address. The OS releases it at process exit. Report cleanup failure.
    bool Close() noexcept
    {
        if (!address_) return true;
        Clear();
        if (!unregister_ || unregister_(address_) != S_OK) return false;
        void* memory = address_;
        const size_t size = bytes_;
        address_ = nullptr;
        bytes_ = 0;
        unregister_ = nullptr;
        const bool unlocked = ::VirtualUnlock(memory, size) != FALSE;
        const bool freed = ::VirtualFree(memory, 0, MEM_RELEASE) != FALSE;
        return unlocked && freed;
    }
};
}
#endif
