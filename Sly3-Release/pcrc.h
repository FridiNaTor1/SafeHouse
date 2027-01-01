#pragma once

// Fly a clone of the local Sly 3 helicopter. Its own mission copy, grappling
// script, pad bindings and job state remain under the level's control.

struct SW;
struct LO;

// Existing input, compatibility tests and flat VR view use this legacy id.
// Never bind the donor id here, as that would break story grapple controls.
inline constexpr int kRcChopperOid = 50723;
inline constexpr int kDebugChopperWorld = 15;  // h_ext
inline constexpr int kDebugChopperUsa = 68717;
inline constexpr int kDebugChopperBody = 38010;

struct ALO;
bool FPcRcBomb(const ALO* shot);
bool FPcRcHook(const ALO* shot);
bool FPcRcActive();                       // flying (or waiting for the chopper's file)
bool FPcRcPending();                      // waiting for the chopper's file
const char* PchzPcRcStatus();             // the menu row's value: "Off", "Loading", "Flying", "Not available"
void RequestPcRc(SW* psw, bool fOn);      // the menu's row: on (the chopper made and flown) / off (back to the player)
bool FPcRcObject(const LO* plo);          // plo is the flown chopper or one of its parts (pccharacter.cpp: no puppet on it)

// each step after the world's update (Debug keys off: turned off)
void UpdatePcRc(SW* psw, bool fDebugKeys);
