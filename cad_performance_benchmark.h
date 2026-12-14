#ifndef FORGECAD_PERFORMANCE_BENCHMARK_H
#define FORGECAD_PERFORMANCE_BENCHMARK_H

#include <QStringList>

namespace ForgeCad {
int runGizmoBenchmark(const QStringList &arguments);
int runPerformanceBenchmark(const QStringList &arguments);
}

#endif
