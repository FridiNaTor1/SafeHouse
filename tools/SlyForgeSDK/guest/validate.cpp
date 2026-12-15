#include "include-host/guest_preflight.h"
#include <iostream>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

int main(int argc, char** argv) {
    bool behavior=false, provide=false, call=false, cameraRead=false, cameraWrite=false, uiDraw=false, uiInput=false, gadgetRead=false;
    for (int i=1;i<argc;++i) {
        const std::string_view arg(argv[i]);
        if (arg=="--behavior") behavior=true;
        else if (arg=="--provide") provide=true;
        else if (arg=="--call") call=true;
        else if (arg=="--gadget-read") gadgetRead=true;
        else if (arg=="--camera-read") cameraRead=true;
        else if (arg=="--camera-write") cameraWrite=true;
        else if (arg=="--ui-draw") uiDraw=true;
        else if (arg=="--ui-input") uiInput=true;
        else return 2;
    }
    // Read stdin in binary mode on Windows. The SDK streams a bounded artifact.
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
#endif
    std::vector<uint8_t> module(8 * 1024 * 1024 + 1);
    std::cin.read(reinterpret_cast<char*>(module.data()), module.size());
    std::string error;
    if (std::cin.bad() || !slyforge::ValidateGuest(module.data(), std::cin.gcount(), error, behavior, provide, call,
                                                  cameraRead, cameraWrite, uiDraw, uiInput, gadgetRead)) {
        std::cerr << "Guest ABI 0.1: " << error << '\n';
        return 1;
    }
    std::cout << (behavior ? "Behavior ABI 1/2" : "Guest ABI 0.1") << " structure OK\n";
}
