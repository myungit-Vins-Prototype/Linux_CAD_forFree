#pragma once
#include "cad_drawing_style.h"
#include <functional>

class QWidget;

namespace ForgeCad {
void showDrawingOptionsDialog(QWidget *parent, DrawingStyle initial,
                              const std::function<QString(const DrawingStyle &)> &apply);
}
