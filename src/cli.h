#pragma once

#include <QStringList>

#include "paths.h"

namespace Cli {

// Returns true if the invocation should run headless (no GUI window needed).
bool isCliCommand(const QStringList &args);

// Executes CLI/TUI command inside a QCoreApplication and returns exit code.
int run(const QStringList &args, const AppPaths &paths = AppPaths::defaults());

} // namespace Cli
