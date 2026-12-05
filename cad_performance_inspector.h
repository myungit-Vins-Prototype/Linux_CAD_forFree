#ifndef FORGECAD_PERFORMANCE_INSPECTOR_H
#define FORGECAD_PERFORMANCE_INSPECTOR_H

#include <QString>
#include <functional>
#include <cstdint>
#include <vector>

class CadViewport;
class QMainWindow;
class QMenu;

namespace ForgeCad {

class RenderMetrics;
struct RenderSample;

struct PerformanceContext {
    QString renderer;
    QString model;
    int width = 0, height = 0, samples = 0;
    int bodies = 0;
};

void addPerformanceInspector(QMainWindow &window, QMenu &menu, CadViewport &viewport,
                             std::function<QString()> renderer);
PerformanceContext performanceContext(const CadViewport &viewport, QString renderer, const QString &model);
bool savePerformanceTrace(const QString &path, const PerformanceContext &context,
                          const std::vector<RenderSample> &samples, std::uint64_t overwritten);

}

#endif
