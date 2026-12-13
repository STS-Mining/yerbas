// Distributed under the MIT software license, see COPYING.
#include "austrabyte_posix.h"
#include <csignal>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <netinet/in.h>

void require(bool value, const char* message)
{
    if (!value) throw std::runtime_error(message);
}

void flags(int fd, bool nonblocking, const char* stage)
{
    if (fd < 0) throw std::runtime_error(std::string(stage) + ": descriptor missing: " + std::strerror(errno));
    require((::fcntl(fd, F_GETFD) & FD_CLOEXEC) != 0, "descriptor could leak across exec");
    require(bool(::fcntl(fd, F_GETFL) & O_NONBLOCK) == nonblocking, "wrong blocking mode");
}

int main()
{
    namespace P = AustrabytePosix;
    try {
        ::signal(SIGPIPE, SIG_DFL);
        require(!P::OwningPeer(-1), "invalid descriptor authenticated");
        int internet = P::Socket(AF_INET, true);
        flags(internet, true, "Internet socket");
        require(!P::OwningPeer(internet), "Internet socket authenticated as local control");
        ::close(internet);
        char directory[] = "/tmp/abyte-posix-XXXXXX";
        require(::mkdtemp(directory) != nullptr, "temporary directory failed");
        const std::string path = std::string(directory) + "/control.sock";
        sockaddr_un address{};
        address.sun_family = AF_UNIX;
        require(path.size() < sizeof(address.sun_path), "socket path too long");
        std::memcpy(address.sun_path, path.c_str(), path.size() + 1);
#if defined(__APPLE__)
        int unsafe = ::socket(AF_UNIX, SOCK_STREAM, 0);
        require(unsafe >= 0, "unsafe-listener fixture creation failed");
        require(P::Accept(unsafe) == -1 && errno == EINVAL,
                "listener without SIGPIPE protection must be rejected");
        ::close(unsafe);
#endif
        int listener = P::Socket(AF_UNIX);
        flags(listener, false, "local listener");
        require(::bind(listener, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0 &&
                ::listen(listener, 2) == 0, "private listener failed");
        pid_t child = ::fork();
        require(child >= 0, "fork failed");
        if (child == 0) {
            ::close(listener);
            int client = P::Socket(AF_UNIX);
            if (client < 0 || ::connect(client, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0 ||
                !P::OwningPeer(client) || P::Send(client, "x", 1) != 1) _exit(1);
            ::close(client);
            _exit(0);
        }
        int accepted = P::Accept(listener, nullptr, nullptr, true);
        flags(accepted, true, "accepted child");
        require(P::OwningPeer(accepted), "same-user child not authenticated");
        int status = 0;
        require(::waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0,
                "client could not authenticate server or send");
        char value = 0;
        require(::recv(accepted, &value, 1, 0) == 1 && value == 'x', "transport bytes changed");
        // The child has exited and closed its endpoint. The accepted
        // socket must retain SIGPIPE suppression inherited from its listener.
        require(P::Send(accepted, "y", 1) == -1 && errno == EPIPE,
                "accepted closed-peer send must fail without SIGPIPE");
        ::close(accepted);
        ::close(listener);
        require(::unlink(path.c_str()) == 0 && ::rmdir(directory) == 0, "test cleanup failed");
        int pair[2];
        require(::socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0, "socket pair failed");
        require(P::Configure(pair[0], false) == pair[0], "socket configuration failed");
        flags(pair[0], false, "closed-peer socket");
        ::close(pair[1]);
        ::signal(SIGPIPE, SIG_DFL);
        require(P::Send(pair[0], "x", 1) == -1 && errno == EPIPE, "closed peer must reject send without SIGPIPE");
        ::close(pair[0]);
        std::cout << "AUSTRABYTE_POSIX_TRANSPORT=1\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
