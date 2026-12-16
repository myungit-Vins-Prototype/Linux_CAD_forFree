#pragma once
#include <functional>
#include <QString>
#include <QVector>
struct DocumentState;
class QMainWindow;
class QMenu;
class QAction;
class CadViewport;

namespace ForgeCad {
// Il worker non modifica il numero di stadi né gli indici della storia.
bool canRebuildAssembly(const DocumentState &state,const QVector<int> &changed);
QString rebuildAssemblyHistory(DocumentState &state,const QVector<int> &changed,int quality=-1,int deferredDisplay=-1);
void primeFlexibleSource(CadViewport &view);
int inspectLinkedPart(const QString &path);
void installAssemblyWorkspace(QMainWindow *window, CadViewport *view, QMenu *functions, QMenu *primitive,
                              QAction *importAction, const std::function<void(int)> &edit);
void setAssemblyWorkspace(QMainWindow *window, bool enabled);
QAction *addComponentEditAction(QMenu &menu, CadViewport *view, int tip);
void refreshAssemblyTree(QMainWindow *window, CadViewport *view);
void closedChainDialog(QMainWindow *window, CadViewport *view, int edited = -1);
QString insertAssemblyPart(CadViewport *view, const QString &path);
}
