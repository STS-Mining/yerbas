#!/usr/bin/env python3
"""Windows-only native fixtures for private development CI, never user files."""
import csv
import ctypes as C
from ctypes import wintypes as T
import functools
import os
import pathlib
import subprocess
import time

if os.name != "nt":
    raise RuntimeError("Windows fixtures require native Windows Python")

K = C.WinDLL("kernel32", use_last_error=True)
A = C.WinDLL("advapi32", use_last_error=True)
INVALID = C.c_void_p(-1).value
OWNER_DACL = 0x00000001 | 0x00000004
PROTECTED_DACL = 0x80000000

def bind(library, name, result, *arguments):
    fn = getattr(library, name)
    fn.restype = result
    fn.argtypes = arguments
    return fn

create = bind(K, "CreateFileW", T.HANDLE, T.LPCWSTR, T.DWORD, T.DWORD,
              T.LPVOID, T.DWORD, T.DWORD, T.HANDLE)
close = bind(K, "CloseHandle", T.BOOL, T.HANDLE)
local_free = bind(K, "LocalFree", T.HLOCAL, T.HLOCAL)
descriptor_from_string = bind(A, "ConvertStringSecurityDescriptorToSecurityDescriptorW",
                              T.BOOL, T.LPCWSTR, T.DWORD, C.POINTER(T.LPVOID), C.POINTER(T.DWORD))
set_security = bind(A, "SetFileSecurityW", T.BOOL, T.LPCWSTR, T.DWORD, T.LPVOID)
get_security = bind(A, "GetFileSecurityW", T.BOOL, T.LPCWSTR, T.DWORD, T.LPVOID,
                    T.DWORD, C.POINTER(T.DWORD))
sid_from_string = bind(A, "ConvertStringSidToSidW", T.BOOL, T.LPCWSTR, C.POINTER(T.LPVOID))
equal_sid = bind(A, "EqualSid", T.BOOL, T.LPVOID, T.LPVOID)
valid_sid = bind(A, "IsValidSid", T.BOOL, T.LPVOID)
valid_acl = bind(A, "IsValidAcl", T.BOOL, T.LPVOID)
get_owner = bind(A, "GetSecurityDescriptorOwner", T.BOOL, T.LPVOID,
                 C.POINTER(T.LPVOID), C.POINTER(T.BOOL))
get_dacl = bind(A, "GetSecurityDescriptorDacl", T.BOOL, T.LPVOID,
                C.POINTER(T.BOOL), C.POINTER(T.LPVOID), C.POINTER(T.BOOL))
get_control = bind(A, "GetSecurityDescriptorControl", T.BOOL, T.LPVOID,
                   C.POINTER(T.WORD), C.POINTER(T.DWORD))
get_acl_information = bind(A, "GetAclInformation", T.BOOL, T.LPVOID,
                           T.LPVOID, T.DWORD, C.c_int)
get_ace = bind(A, "GetAce", T.BOOL, T.LPVOID, T.DWORD, C.POINTER(T.LPVOID))

class AclSizeInformation(C.Structure):
    _fields_ = [("ace_count", T.DWORD), ("bytes_in_use", T.DWORD),
                ("bytes_free", T.DWORD)]

class AccessAllowedAce(C.Structure):
    _fields_ = [("ace_type", C.c_ubyte), ("ace_flags", C.c_ubyte),
                ("ace_size", T.WORD), ("mask", T.DWORD),
                ("sid_start", T.DWORD)]

wait_pipe = bind(K, "WaitNamedPipeW", T.BOOL, T.LPCWSTR, T.DWORD)
peek = bind(K, "PeekNamedPipe", T.BOOL, T.HANDLE, T.LPVOID, T.DWORD,
            C.POINTER(T.DWORD), C.POINTER(T.DWORD), C.POINTER(T.DWORD))
read = bind(K, "ReadFile", T.BOOL, T.HANDLE, T.LPVOID, T.DWORD, C.POINTER(T.DWORD), T.LPVOID)
write = bind(K, "WriteFile", T.BOOL, T.HANDLE, T.LPCVOID, T.DWORD, C.POINTER(T.DWORD), T.LPVOID)

class SecurityAttributes(C.Structure):
    _fields_ = [("length", T.DWORD), ("descriptor", T.LPVOID),
                ("inherit", T.BOOL)]

create_directory = bind(K, "CreateDirectoryW", T.BOOL, T.LPCWSTR,
                        C.POINTER(SecurityAttributes))

class FileInformation(C.Structure):
    _fields_ = [("attributes", T.DWORD), ("creation", T.FILETIME),
                ("access", T.FILETIME), ("write", T.FILETIME),
                ("serial", T.DWORD), ("size_high", T.DWORD), ("size_low", T.DWORD),
                ("links", T.DWORD), ("high", T.DWORD), ("low", T.DWORD)]

file_info = bind(K, "GetFileInformationByHandle", T.BOOL, T.HANDLE, C.POINTER(FileInformation))

def checked(ok):
    if not ok:
        raise C.WinError(C.get_last_error())

@functools.lru_cache(maxsize=1)
def sid():
    output = subprocess.check_output(["whoami.exe", "/user", "/fo", "csv", "/nh"], text=True)
    row = next(csv.reader(output.splitlines()))
    assert len(row) == 2 and row[1].startswith("S-1-")
    return row[1]

def private_acl(path, broad=False):
    owner = sid()
    sddl = f"O:{owner}D:P(A;;FA;;;{owner})" + ("(A;;FR;;;WD)" if broad else "")
    descriptor = T.LPVOID()
    checked(descriptor_from_string(sddl, 1, C.byref(descriptor), None))
    try:
        checked(set_security(str(path), OWNER_DACL | PROTECTED_DACL, descriptor))
    finally:
        local_free(descriptor)

def make_directory(path):
    # Exclusive, protected creation: never chmod an existing directory or
    # follow a preexisting link. The owner-only DACL applies from creation.
    owner = sid()
    descriptor = T.LPVOID()
    checked(descriptor_from_string(f"O:{owner}D:P(A;;FA;;;{owner})", 1,
                                   C.byref(descriptor), None))
    try:
        attributes = SecurityAttributes(C.sizeof(SecurityAttributes),
                                        descriptor, False)
        checked(create_directory(str(path), C.byref(attributes)))
    finally:
        local_free(descriptor)

def assert_private(path):
    # Compare binary SIDs, never SDDL display aliases such as LA.
    size = T.DWORD()
    get_security(str(path), OWNER_DACL, None, 0, C.byref(size))
    assert size.value > 0 and C.get_last_error() == 122
    data = C.create_string_buffer(size.value)
    checked(get_security(str(path), OWNER_DACL, data, size.value, C.byref(size)))
    expected = T.LPVOID()
    checked(sid_from_string(sid(), C.byref(expected)))
    try:
        owner, acl = T.LPVOID(), T.LPVOID()
        defaulted, present = T.BOOL(), T.BOOL()
        checked(get_owner(data, C.byref(owner), C.byref(defaulted)))
        assert owner.value and valid_sid(owner) and equal_sid(owner, expected), "Unexpected owner SID"
        checked(get_dacl(data, C.byref(present), C.byref(acl), C.byref(defaulted)))
        assert present.value and acl.value and valid_acl(acl), "Missing or invalid DACL"
        control, revision = T.WORD(), T.DWORD()
        checked(get_control(data, C.byref(control), C.byref(revision)))
        assert control.value & 0x1000, "DACL inheritance not protected"
        info = AclSizeInformation()
        checked(get_acl_information(acl, C.byref(info), C.sizeof(info), 2))
        assert info.ace_count == 1, "Expected exactly one owner ACE"
        raw = T.LPVOID()
        checked(get_ace(acl, 0, C.byref(raw)))
        assert raw.value
        ace = C.cast(raw, C.POINTER(AccessAllowedAce)).contents
        assert ace.ace_size >= C.sizeof(AccessAllowedAce)
        assert ace.ace_type == 0 and ace.ace_flags == 0, "Unexpected ACE type or flags"
        assert ace.mask == 0x001F01FF, "Expected FILE_ALL_ACCESS for owner only"
        ace_sid = T.LPVOID(raw.value + AccessAllowedAce.sid_start.offset)
        assert valid_sid(ace_sid) and equal_sid(ace_sid, expected), "Unexpected ACE SID"
    finally:
        local_free(expected)


def pipe_name(root):
    handle = create(str(root), 0x80, 3, None, 3, 0x02000000 | 0x00200000, None)
    if handle == INVALID:
        raise C.WinError(C.get_last_error())
    try:
        info = FileInformation()
        checked(file_info(handle, C.byref(info)))
        return r"\\.\pipe\AustraByte-private-" + f"{info.serial:08x}{info.high:08x}{info.low:08x}"
    finally:
        checked(close(handle))

def control_present(root):
    present = wait_pipe(pipe_name(root), 1)
    return bool(present or C.get_last_error() in (121, 231))

def pipe_request(root, command):
    path = pipe_name(root)
    deadline = time.monotonic() + 5
    while True:
        handle = create(path, 0xC0020000, 0, None, 3, 0x00100000 | 0x00010000, None)
        if handle != INVALID:
            break
        if time.monotonic() >= deadline:
            raise C.WinError(C.get_last_error())
        time.sleep(0.02)
    try:
        def send(data):
            count = T.DWORD()
            buf = C.create_string_buffer(data)
            checked(write(handle, buf, len(data), C.byref(count), None))
            assert count.value == len(data)
        def receive(limit, newline=False):
            result = bytearray()
            while time.monotonic() < deadline and len(result) < limit:
                available = T.DWORD()
                checked(peek(handle, None, 0, None, C.byref(available), None))
                if not available.value:
                    time.sleep(0.005)
                    continue
                length = min(limit - len(result), available.value, 4096)
                buf = C.create_string_buffer(length)
                count = T.DWORD()
                checked(read(handle, buf, length, C.byref(count), None))
                result.extend(buf.raw[:count.value])
                if newline and b"\n" in result:
                    assert result.endswith(b"\n") and result.count(b"\n") == 1
                    return bytes(result)
                if not newline and len(result) == limit:
                    return bytes(result)
            raise AssertionError("Incomplete native named-pipe fixture reply")
        send(b"A")
        assert receive(1) == b"K"
        send((command + "\n").encode())
        reply = receive(1024 * 1024 + 8193, True)
        send(b"R")
        return reply
    finally:
        checked(close(handle))
