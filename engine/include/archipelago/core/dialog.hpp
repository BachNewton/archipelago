#pragma once

#include <string>

namespace archipelago {

// Shows an error in a message box and waits for the player to close it: for a windowed program
// that has no console to write to.
void showErrorDialog(const std::string& title, const std::string& message);

}  // namespace archipelago
