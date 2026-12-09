#pragma once
// ShadowNet for the games (shadownet/shadownet.h): the player's state as a game sees it, without a request.
// A game started by the launcher shares the launcher's session (SAFEHOUSE_SHADOWNET_DIR); a game started on its own
// has no session folder and asks the player to sign in through the SafeHouse launcher.
#include "shadownet/shadownet.h"

namespace shadownet::game {

enum class Account {
    NoTransport,   // this platform has no HTTPS stack for ShadowNet yet
    Unofficial,    // a fork or local build (no app key)
    NoLauncher,    // started without the launcher: no session folder
    SignedOut,
    Unverified,    // signed in, email not verified: no Cross-Saves, no leaderboards
    Ready,
};

inline Account accountState(const Client& c) {
    switch (availability()) {
    case Availability::NoTransport: return Account::NoTransport;
    case Availability::UnofficialBuild: return Account::Unofficial;
    default: break;
    }
    if (!c.hasSessionStore()) return Account::NoLauncher;
    if (!c.signedIn()) return Account::SignedOut;
    return c.account().value("email_verified", false) ? Account::Ready : Account::Unverified;
}

} // namespace shadownet::game
