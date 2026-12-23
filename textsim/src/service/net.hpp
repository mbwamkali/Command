// Tiny line-based TCP plumbing for the sim service and its clients (POSIX sockets, one thread, no libraries).
// Each message is one line of text (a JSON object). Nothing here knows about the sim.
#pragma once
#include <functional>
#include <string>
#include <vector>

namespace sf::net {

// Listening side: accepts clients, collects their lines, sends lines back. Call poll() from the service loop.
class LineServer {
public:
    ~LineServer();
    bool listen(const std::string& host, int port, std::string& err);   // port 0 = any free port
    int port() const { return port_; }
    // Wait up to timeoutMs for activity; then onLine(client, line) for each complete line received,
    // onOpen(client) for new clients and onClose(client) for ones that went away.
    void poll(int timeoutMs, const std::function<void(int)>& onOpen, const std::function<void(int, const std::string&)>& onLine,
              const std::function<void(int)>& onClose);
    void send(int client, const std::string& line);    // queues line + "\n"; written as the socket allows
    void close(int client);
    std::vector<int> clients() const;
    size_t pendingBytes(int client) const;              // queued, not yet written (a slow client)
private:
    struct Conn { int fd = -1; std::string in, out; bool closing = false; };
    int lfd_ = -1, port_ = 0;
    std::vector<Conn> conns_;
    void flush(Conn& c);
};

// Client side: connect, send lines, read lines (blocking with a timeout).
class LineClient {
public:
    ~LineClient();
    bool connect(const std::string& host, int port, std::string& err);
    bool send(const std::string& line);
    // Returns true with a line, false on timeout (line empty) or when the connection closed (closed() true).
    bool readLine(std::string& line, int timeoutMs);
    bool closed() const { return closed_; }
    int fd() const { return fd_; }
private:
    int fd_ = -1; std::string buf_; bool closed_ = false;
};

} // namespace sf::net
