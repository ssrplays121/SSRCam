#pragma once
#include "app/app_controller.h"

namespace scrcpycam {

// Draws the single-window control panel from PLAN.md's ImGui mockup and
// wires its widgets to AppController per the UI-to-backend binding table.
// Call once per frame between ImGui::NewFrame() and ImGui::Render().
void DrawControlPanel(AppController& controller);

} // namespace scrcpycam

