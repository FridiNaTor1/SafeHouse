#pragma once
// The console's network, shared by everything in SafeHouse.nro that asks a server (launcher/update.cpp, ShadowNet's
// connection in shadownet/spy.cpp): the services are up while someone holds a Network, whichever thread and part of the
// program it is, and closed after the last one.
namespace CaneSwitch
{
class Network
{
public:
    Network();
    ~Network();
    Network(const Network&) = delete;
    Network& operator=(const Network&) = delete;
    // False: airplane mode, no Wi-Fi, or a service did not start. Asks the console, not the internet: it does not wait.
    bool Connected() const;
};
}  // namespace CaneSwitch
