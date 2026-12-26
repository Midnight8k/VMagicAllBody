#pragma once

#include <QString>

// Log file and crash reports. A windowed app has no terminal, so without these a problem on a
// user's PC would leave no trace. Everything stays on the PC; nothing is sent anywhere.
namespace Diagnostics {

// %LOCALAPPDATA%\VMagicAllBody: logs\VMagicAllBody.log (and .old) plus crashes\*.dmp.
QString dataDirectory();
QString logDirectory();
QString crashDirectory();

// Sends Qt's messages to the log file (as well as to the terminal or debugger).
void startLog();

// Writes a minidump when the app crashes. The .pdb from dist\symbols turns it into a call stack.
void installCrashHandler();

} // namespace Diagnostics
