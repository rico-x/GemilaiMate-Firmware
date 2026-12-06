#pragma once

#include <functional>

class Controller;
class SdlDriver;

int runDisplayQa(Controller &controller, SdlDriver &driver, const std::function<void()> &pump, const char *output,
                 bool russian, bool verifyRestart);
