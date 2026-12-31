#pragma once
#include <string>

// Pause UI and gameplay camera are consumers of the same session. Only
// game.cpp owns the renderer and can accept or roll back a pending change.
namespace slyforge::live {
bool available();
std::string title(int page);
int count(int page);
std::string label(int page,int row);
std::string value(int page,int row);
std::string help(int page,int row);
bool enabled(int page,int row);
int child(int page,int row);
void change(int page,int row,int direction);
int cameraFov();
bool firstPerson();
void cameraState(bool eligible,bool applied);
}
