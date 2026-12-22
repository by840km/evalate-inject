#pragma once
#include <string>

namespace LauncherGui {
using InjectFn = int(*)(bool loader, std::string* outMessage);

int Run(bool loaderMode, InjectFn injectFn, int captureStage = -1);
}
