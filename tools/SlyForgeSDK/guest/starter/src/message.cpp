#include <sly/sdk.h>
#include "message.hpp"

int show_message() {
    return sly::hud::message("Hello from SlyForge");
}
