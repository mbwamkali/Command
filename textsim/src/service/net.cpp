#include "net.hpp"
#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

namespace sf::net {

static void nonblock(int fd) { int fl = fcntl(fd, F_GETFL, 0); fcntl(fd, F_SETFL, fl | O_NONBLOCK); }
static void nodelay(int fd) { int one = 1; setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one); }

LineServer::~LineServer() { for (auto& c : conns_) if (c.fd >= 0) ::close(c.fd); if (lfd_ >= 0) ::close(lfd_); }

bool LineServer::listen(const std::string& host, int port, std::string& err) {
    lfd_ = socket(AF_INET, SOCK_STREAM, 0);
    if (lfd_ < 0) { err = std::string("socket: ") + strerror(errno); return false; }
    int one = 1; setsockopt(lfd_, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    sockaddr_in a{}; a.sin_family = AF_INET; a.sin_port = htons(uint16_t(port));
    if (inet_pton(AF_INET, host.c_str(), &a.sin_addr) != 1) { err = "bad listen address '" + host + "' (use an IPv4 address such as 127.0.0.1)"; return false; }
    if (bind(lfd_, reinterpret_cast<sockaddr*>(&a), sizeof a) < 0) { err = "bind " + host + ":" + std::to_string(port) + ": " + strerror(errno); return false; }
    if (::listen(lfd_, 16) < 0) { err = std::string("listen: ") + strerror(errno); return false; }
    socklen_t len = sizeof a; getsockname(lfd_, reinterpret_cast<sockaddr*>(&a), &len); port_ = ntohs(a.sin_port);
    nonblock(lfd_);
    return true;
}

void LineServer::poll(int timeoutMs, const std::function<void(int)>& onOpen, const std::function<void(int, const std::string&)>& onLine,
                      const std::function<void(int)>& onClose) {
    std::vector<pollfd> p; p.push_back({lfd_, POLLIN, 0});
    for (auto& c : conns_) p.push_back({c.fd, short(POLLIN | (c.out.empty() ? 0 : POLLOUT)), 0});
    ::poll(p.data(), p.size(), timeoutMs);
    std::vector<int> opened, closed; std::vector<std::pair<int, std::string>> lines;
    for (size_t k = 1; k < p.size(); ++k) {
        Conn& c = conns_[k - 1];
        if (p[k].revents & (POLLIN | POLLHUP | POLLERR)) {
            char buf[65536];
            for (;;) {
                ssize_t n = ::recv(c.fd, buf, sizeof buf, 0);
                if (n > 0) { c.in.append(buf, size_t(n)); continue; }
                if (n == 0 || (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) c.closing = true;
                break;
            }
            size_t s = 0, e;
            while ((e = c.in.find('\n', s)) != std::string::npos) {
                std::string l = c.in.substr(s, e - s); if (!l.empty() && l.back() == '\r') l.pop_back();
                if (!l.empty()) lines.push_back({c.fd, l});
                s = e + 1;
            }
            c.in.erase(0, s);
            if (c.in.size() > (1u << 20)) c.closing = true;   // a line over 1 MB: not a client of ours
        }
        if (p[k].revents & POLLOUT) flush(c);
    }
    if (p[0].revents & POLLIN) for (;;) {
        int fd = accept(lfd_, nullptr, nullptr);
        if (fd < 0) break;
        nonblock(fd); nodelay(fd); conns_.push_back({fd, "", "", false}); opened.push_back(fd);
    }
    for (int fd : opened) onOpen(fd);
    for (auto& [fd, l] : lines) onLine(fd, l);
    for (auto it = conns_.begin(); it != conns_.end();) {
        if (it->closing) { closed.push_back(it->fd); ::close(it->fd); it = conns_.erase(it); } else ++it;
    }
    for (int fd : closed) onClose(fd);
}

void LineServer::flush(Conn& c) {
    while (!c.out.empty()) {
        ssize_t n = ::send(c.fd, c.out.data(), c.out.size(), MSG_NOSIGNAL);
        if (n > 0) { c.out.erase(0, size_t(n)); continue; }
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) break;
        c.closing = true; break;
    }
}

void LineServer::send(int client, const std::string& line) {
    for (auto& c : conns_) if (c.fd == client) {
        if (c.out.size() > (64u << 20)) { c.closing = true; return; }   // 64 MB behind: drop the client rather than stall the battle
        c.out += line; c.out += '\n'; flush(c); return;
    }
}
void LineServer::close(int client) { for (auto& c : conns_) if (c.fd == client) { flush(c); c.closing = true; } }
std::vector<int> LineServer::clients() const { std::vector<int> v; for (auto& c : conns_) if (!c.closing) v.push_back(c.fd); return v; }
size_t LineServer::pendingBytes(int client) const { for (auto& c : conns_) if (c.fd == client) return c.out.size(); return 0; }

// ---------------------------------------------------------------- client
LineClient::~LineClient() { if (fd_ >= 0) ::close(fd_); }

bool LineClient::connect(const std::string& host, int port, std::string& err) {
    addrinfo hints{}, *res = nullptr; hints.ai_family = AF_INET; hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &res) != 0 || !res) { err = "cannot resolve " + host; return false; }
    fd_ = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd_ < 0 || ::connect(fd_, res->ai_addr, res->ai_addrlen) < 0) { err = "connect " + host + ":" + std::to_string(port) + ": " + strerror(errno); freeaddrinfo(res); return false; }
    freeaddrinfo(res); nodelay(fd_);
    return true;
}

bool LineClient::send(const std::string& line) {
    std::string s = line + "\n"; size_t off = 0;
    while (off < s.size()) { ssize_t n = ::send(fd_, s.data() + off, s.size() - off, MSG_NOSIGNAL); if (n <= 0) { if (errno == EINTR) continue; closed_ = true; return false; } off += size_t(n); }
    return true;
}

bool LineClient::readLine(std::string& line, int timeoutMs) {
    line.clear();
    for (;;) {
        size_t e = buf_.find('\n');
        if (e != std::string::npos) { line = buf_.substr(0, e); buf_.erase(0, e + 1); if (!line.empty() && line.back() == '\r') line.pop_back(); return true; }
        if (closed_) return false;
        pollfd p{fd_, POLLIN, 0};
        int r = ::poll(&p, 1, timeoutMs);
        if (r <= 0) return false;
        char buf[65536]; ssize_t n = ::recv(fd_, buf, sizeof buf, 0);
        if (n <= 0) { closed_ = true; return false; }
        buf_.append(buf, size_t(n));
    }
}

} // namespace sf::net
