#include "StandaloneDriver.h"

// The regular targets provide the Driver vtable in their panel driver.
bool Driver::isCompatible() { return false; }
void Driver::init() {}
void Driver::setBrightness(int) {}
bool Driver::supportsSDCard() { return false; }
bool Driver::installSDCard() { return false; }
