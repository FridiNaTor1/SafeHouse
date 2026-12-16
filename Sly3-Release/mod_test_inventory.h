#pragma once

#include <string>
#include <vector>

struct GLFWwindow;
struct SW;
struct SCENEGLOBSET;

namespace sly3 {
struct TestInventoryItem {
    std::string name, category, detail;
    int icon = 0;
    const SCENEGLOBSET* preview = nullptr; // Borrowed from this test floor only.
};

struct TestInventoryInput {
    int selected = -1;
    bool open = false, fly = false, place = false, undo = false;
    float forward = 0, right = 0, up = 0, lookX = 0, lookY = 0, wheel = 0, rotate = 0;
    bool fast = false;
};

// The catalog is stable for the lifetime of a single test floor.
const TestInventoryInput& UpdateTestInventory(SW* world, const std::vector<TestInventoryItem>& items);
void TestInventoryFeedback(const char* message, bool error = false);
void DrawTestInventory(const SW* world);
bool FTestInventoryCapture();
bool FTestInventoryView();
bool FTestInventoryOpen();

// PC input samples before the game's bindings. The same path accepts the
// existing test keys, cursor and mouse counts in a headless run.
struct TestInventoryMouse {
    float x = -1, y = -1, dx = 0, dy = 0;
    int wheel = 0;
    bool left = false, right = false, moved = false;
};
bool TestInventoryKey(GLFWwindow* window, int key);
TestInventoryMouse ReadTestInventoryMouse(GLFWwindow* window);
void PollTestInventory(GLFWwindow* window);
}
