#include <sly/sdk.h>
#include "message.hpp"

int show_fuel(int percent) {
    if (percent < 0 || percent > 100) return SLY_E_INVALID_ARGUMENT;
    char text[] = "Jetpack fuel 100%";
    char* digit = text + sizeof("Jetpack fuel ") - 1;
    if (percent == 100) *digit++ = '1';
    if (percent >= 10) *digit++ = char('0' + percent / 10 % 10);
    *digit++ = char('0' + percent % 10);
    *digit++ = '%';
    return sly_hud_set_message(text, unsigned(digit - text));
}
