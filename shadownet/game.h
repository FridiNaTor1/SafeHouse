#pragma once
// ShadowNet for the games (shadownet/shadownet.h): the player's state as a game sees it, without a request.
// A game started by the launcher shares the launcher's session (SAFEHOUSE_SHADOWNET_DIR); a game started on its own
// has no session folder and asks the player to sign in through the SafeHouse launcher.
#include "shadownet/shadownet.h"

namespace shadownet::game {

enum class Account {
    NoLauncher,    // started without the launcher: no session folder
    SignedOut,
    Ready,
};

inline Account accountState(const Client& c) {
    if (!c.hasSessionStore()) return Account::NoLauncher;
    return c.signedIn() ? Account::Ready : Account::SignedOut;
}

} // namespace shadownet::game
