#include "sdrbrightnesscontroller.h"

SdrBrightnessController::SdrBrightnessController(QObject *parent) : QObject(parent)
{
    ready_ = true;
}

SdrBrightnessController::~SdrBrightnessController() = default;
int SdrBrightnessController::minimumBrightness() const { return 0; }
int SdrBrightnessController::maximumBrightness() const { return 0; }
QVariantMap SdrBrightnessController::brightness() const { return {}; }
QString SdrBrightnessController::name(int) const { return {}; }
void SdrBrightnessController::initialize() {}
void SdrBrightnessController::setBrightness(int, int) {}
