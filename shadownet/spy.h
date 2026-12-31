#pragma once
// ShadowNet's connection: ShadowNet is powered by WarriorSpy (github.com/FridiNaTor1/WarriorSpy, docs/PROTOCOL.md
// "The account channel"). One TCP connection carries one request, sealed with ChaCha20-Poly1305 under keys that only the
// server with the known account key can derive (X25519); passwords and keys never travel any other way.
//
// Every call blocks: only for a worker thread (tasks.h). The same code on every platform; nothing but sockets and
// Libraries/monocypher below it.
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace shadownet::spy {

// The operations and statuses used here
enum Op : uint8_t {
    Create = 1, SignIn = 2, Download = 5, Upload = 4, DeleteSave = 6, GetKey = 8, EndKey = 9, Achievements = 14, Saves = 20,
    HandIn = 21, Scores = 22, Manage = 23
};
enum Status : uint8_t {
    Ok, BadRequest, Denied, Taken, Limited, Full, Disabled, TooLarge, Empty, Suspended, UpdateRequired, Implausible, NotCounted, Changed
};
inline constexpr size_t kRecord = 60000;   // the most bytes of a save in one record

// No answer, or none that can be trusted
struct Failure : std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct Reply {
    int status = -1;
    std::vector<std::string> fields;
    std::string at(size_t i) const { return i < fields.size() ? fields[i] : std::string(); }
};

// Where the server is. pin: the SHA-256 of its account key, in hexadecimal.
struct Server {
    std::string host;
    uint16_t port = 0;
    std::string pin;
};
// The one server; for tests SHADOWNET_SERVER=127.0.0.1:PORT:PIN (PIN: its account key in hex) names a private one on this machine, and no other.
Server server();

class Connection {
public:
    Connection();   // to server(); Failure when it cannot be reached or is not the one
    ~Connection();
    Connection(const Connection&) = delete;
    Connection& operator=(const Connection&) = delete;
    // The one request: the title, then the fields (up to 255 bytes each, 496 in all)
    Reply request(Op op, const std::string& title, const std::vector<std::string>& fields);
    Reply reply();                        // a later one (the end of an upload)
    void send(std::string_view data);     // a record of an upload
    std::string receive();                // a record of a download

private:
    struct Channel;
    std::unique_ptr<Channel> m;
};

// On: the requests under way fail within a moment, and new ones at once, until it is off again. For a program whose
// threads must have ended before it does (the Switch's), or before another part of it goes on.
void refuse(bool on);

std::string sha256(std::string_view data);   // 32 bytes
std::string hex(std::string_view bytes);
std::string unhex(std::string_view text);    // "" when it is not hexadecimal

} // namespace shadownet::spy
