#include <sly/sdk.h>
#include <sly/ui.h>

// All button hints follow the native prompt settings. No input is read.
int sly_mod_init() { return sly::hud::message("Controls  %{input:L1}  /  %{input:R1}"); }

void sly_mod_update(float) {
    static slyforge::ui::Canvas panel{};
    panel.reset();
    panel.rect(84, 146, 472, 222, 0x10172BF2);
    panel.rect(84, 146,   4, 222, 0x70E5D4FF);
    panel.label(104, 158, 380, 18, "Controller prompts", 0x70E5D4FF);
    panel.label(104, 194, 104, 16, "%{input:Cross} Cross");
    panel.label(216, 194, 104, 16, "%{input:Circle} Circle");
    panel.label(328, 194, 104, 16, "%{input:Square} Square");
    panel.label(440, 194, 104, 16, "%{input:Triangle} Triangle");
    panel.label(104, 228, 104, 16, "%{input:Up} Up");
    panel.label(216, 228, 104, 16, "%{input:Right} Right");
    panel.label(328, 228, 104, 16, "%{input:Down} Down");
    panel.label(440, 228, 104, 16, "%{input:Left} Left");
    panel.label(104, 262, 104, 16, "%{input:L1} L1");
    panel.label(216, 262, 104, 16, "%{input:R1} R1");
    panel.label(328, 262, 104, 16, "%{input:L2} L2");
    panel.label(440, 262, 104, 16, "%{input:R2} R2");
    panel.label(104, 296, 104, 16, "%{input:L3} L3");
    panel.label(216, 296, 104, 16, "%{input:R3} R3");
    panel.label(328, 296, 104, 16, "%{input:Start} Start");
    panel.label(440, 296, 104, 16, "%{input:Select} Select");
    panel.label(104, 335, 424, 14, "Hold %{input:L1} and press %{input:Cross}");
    slyforge::ui::submit(panel);
}
void sly_mod_shutdown() { sly::hud::clear(); }
