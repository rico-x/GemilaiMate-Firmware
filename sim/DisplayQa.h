#pragma once

#include <functional>

class Controller;
class SdlDriver;

int runDisplayQa(Controller &controller, SdlDriver &driver, const std::function<void()> &pump, const char *output,
                 bool russian, bool verifyRestart);

// Screens for the documentation: the default profile, a heated boiler and a running shot instead of QA fixtures.
int runDocsScreens(Controller &controller, SdlDriver &driver, const std::function<void()> &pump, const char *output);
