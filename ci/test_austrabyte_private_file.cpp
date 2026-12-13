// Distributed under the MIT software license, see COPYING.
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>
#include <sys/stat.h>
#include "austrabyte_private_file.h"

void require(bool value, const char* message)
{
    if (!value) throw std::runtime_error(message);
}
int main()
{
    namespace P = AustrabytePrivateFile;
    try {
        require(P::DisableDumps() == 0, "cannot protect wallet process");
#if defined(__linux__)
        require(::prctl(PR_GET_DUMPABLE, 0, 0, 0, 0) == 0, "process remains dumpable");
#else
        struct rlimit limit{};
        require(::getrlimit(RLIMIT_CORE, &limit) == 0 && limit.rlim_cur == 0 && limit.rlim_max == 0,
                "core dump limit remains enabled");
#endif
        char directory[] = "/tmp/abyte-file-XXXXXX";
        require(::mkdtemp(directory) != nullptr, "test directory creation failed");
        const std::string target = std::string(directory) + "/wallet";
        std::string seed = std::string(directory) + "/temp-XXXXXX";
        char* temporary = &seed[0];
        int fd = P::CreateTemporary(temporary);
        require(fd >= 0, "temporary creation failed");
        struct stat info{};
        require(::fstat(fd, &info) == 0 && (info.st_mode & 0777) == 0600 && info.st_nlink == 1,
                "temporary file permissions not private");
        require((::fcntl(fd, F_GETFD) & FD_CLOEXEC) != 0, "wallet descriptor could leak across exec");
        require(::write(fd, "record", 6) == 6 && ::fsync(fd) == 0, "record write failed");
        ::close(fd);
        require(P::PublishNew(temporary, target.c_str()) == 0, "initial publication failed");
        require(::access(temporary, F_OK) == -1 && errno == ENOENT, "publication left temporary name");
        seed = std::string(directory) + "/temp-XXXXXX";
        temporary = &seed[0];
        fd = P::CreateTemporary(temporary);
        require(fd >= 0, "second temporary creation failed");
        ::close(fd);
        require(P::PublishNew(temporary, target.c_str()) == -1 && errno == EEXIST,
                "existing wallet overwritten");
        fd = ::open(target.c_str(), O_RDONLY | O_NOFOLLOW);
        char data[7]{};
        require(fd >= 0 && ::read(fd, data, 6) == 6 && std::strcmp(data, "record") == 0,
                "rejected publication changed original bytes");
        ::close(fd);
        const auto link = std::string(directory) + "/link";
        require(::symlink(target.c_str(), link.c_str()) == 0, "symlink fixture failed");
        require(P::PublishNew(temporary, link.c_str()) == -1 && errno == EEXIST,
                "symlink destination overwritten");
        fd = ::open(directory, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        require(fd >= 0 && ::fsync(fd) == 0, "directory synchronization unsupported");
        ::close(fd);
        ::unlink(temporary); ::unlink(link.c_str()); ::unlink(target.c_str()); ::rmdir(directory);
        std::cout << "AUSTRABYTE_PRIVATE_FILE=1\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << ": " << std::strerror(errno) << '\n';
        return 1;
    }
}
