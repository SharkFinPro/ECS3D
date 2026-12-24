#ifndef CONSOLEWINDOW_H
#define CONSOLEWINDOW_H

// Opens a console window for a GUI-subsystem process and points stdout/stderr (and std::cout/std::cerr)
// at it. Returns whether a console is available afterwards. A no-op returning true off Windows.
bool openConsoleWindow();

// Points stdout and stderr at this process's console where they have no handle, as in a child started with only
// its stdin redirected. A stream that already goes somewhere is left alone. A no-op off Windows.
void attachMissingOutputToConsole();

#endif  // CONSOLEWINDOW_H
