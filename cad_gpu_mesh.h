#pragma once

#include "cad_display_vectors.h"

namespace ForgeCad {

// Vista non proprietaria. La cache GL trattiene BodyDisplay, la scena bgfx
// trattiene gli stessi canali per valore nella funzione di packing.
struct GpuFaceView {
    const QVector3D *positions = nullptr, *normals = nullptr;
    const void *indices = nullptr;
    qsizetype points = 0, corners = 0, width = 0;

    static GpuFaceView from(const DisplayVectors &positions, const DisplayVectors &normals) {
        const auto *order = positions.indices();
        if (!order || order != normals.indices() || !order->size() || order->size() % 3) return {};
        GpuFaceView view;
        qsizetype normalCount = 0;
        positions.visitStorage([&](const auto &data) {
            using T = typename std::decay_t<decltype(data)>::value_type;
            if constexpr (std::is_same_v<T, QVector3D>) {
                view.positions = data.constData();
                view.points = data.size();
            } else {
                view.indices = data.constData();
                view.corners = data.size();
                view.width = sizeof(T);
            }
        });
        normals.visitStorage([&](const auto &data) {
            using T = typename std::decay_t<decltype(data)>::value_type;
            if constexpr (std::is_same_v<T, QVector3D>) {
                view.normals = data.constData();
                normalCount = data.size();
            }
        });
        return view.points && view.points == normalCount ? view : GpuFaceView{};
    }

    quint64 indexBytes() const { return quint64(corners) * width; }
};

}
