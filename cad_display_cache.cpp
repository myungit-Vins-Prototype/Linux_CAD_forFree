#include "cad_render_metrics.h"
#include "cad_display_cache.h"
#include "cad_gpu_mesh.h"
#include <QMatrix3x3>
#include <QMatrix4x4>
#include <QOpenGLContext>
#include <QOpenGLExtraFunctions>
#include <QOpenGLFunctions>
#include <QVector4D>
#include <algorithm>
#include <limits>
#include <set>

namespace ForgeCad {
namespace {
void setPrimitiveRestartIndex(GLuint index) {
    using Function = void (*)(GLuint);
    const auto function = reinterpret_cast<Function>(
        QOpenGLContext::currentContext()->getProcAddress("glPrimitiveRestartIndex"));
    if (function) function(index);
}
}

DisplayCache::Statistics DisplayCache::statistics() const {
    Statistics result;result.entries=entries_.size();
    std::set<const void *> seen;
    const auto storage=[&](const auto &array) {
        if (!array.isEmpty() && seen.insert(array.constData()).second)
            result.sourceStorageBytes+=std::size_t(array.capacity())*sizeof(*array.constData());
    };
    const auto source=[&](auto &&visit,const BodyDisplay &display, bool ready) -> void {
        display.vertices.visitStorage(storage);display.normals.visitStorage(storage);storage(display.edges);
        // Il contenitore dei bordi fa parte della chiave. Scorrerlo su un
        // BodyDisplay non const provocherebbe il distacco della copia Qt.
        for (const auto &edge : display.edges) {
            storage(edge);
            if (ready && edge.size() >= 2)
                result.readyBufferBytes += std::size_t(edge.size()) * sizeof(QVector3D);
        }
        storage(display.edgeIds);storage(display.faceIds);storage(display.triangleFaces);
        storage(display.faceLabelPoints);storage(display.constructionCurves);
        for(const auto &curve:display.constructionCurves)storage(curve);
        storage(display.faceEdges);for(const auto &edges:display.faceEdges)storage(edges);
        storage(display.instanceTransforms);
        if(display.instancedBase)visit(visit,*display.instancedBase,false);
    };
    for(const auto &entry:entries_) {
        source(source,entry->source,entry->ready);
        if(entry->ready) {
            const auto view = GpuFaceView::from(entry->source.vertices, entry->source.normals);
            result.readyBufferBytes += entry->faceIndexType
                ? 2 * view.points * sizeof(QVector3D) + view.indexBytes()
                : std::size_t(entry->source.vertices.size()+entry->source.normals.size())*sizeof(QVector3D);
            result.readyBufferBytes+=std::size_t(entry->lineIndicesCount)*sizeof(GLuint);
        }
    }
    return result;
}

void DisplayCache::clear() {
    if (auto *counts = RenderMeasurement::counters())
        for (const auto &entry : entries_) if (entry->ready) counts->retiredBuffers += entry->faceIndexType ? 5 : 4;
    entries_.clear();
    faceShader_.reset();
    lineShader_.reset();
    shadersTried_ = false;
    faceMatricesDirty_ = true;
    lineMatricesDirty_ = true;
    lightingDirty_ = true;
}
void DisplayCache::beginFrame() {
    ++frame_;
    entries_.erase(std::remove_if(entries_.begin(), entries_.end(), [this](const auto &e) {
        return e->used + 2 < frame_;
    }), entries_.end());
}
void DisplayCache::endFrame() {
    // Un viewport statico puo' non disegnare altri frame: non attendere due
    // ridisegni futuri per liberare le vecchie mesh CPU e i loro VBO.
    entries_.erase(std::remove_if(entries_.begin(), entries_.end(), [this](const auto &entry) {
        const bool retired = entry->used != frame_;
        if (retired && entry->ready)
            if (auto *counts = RenderMeasurement::counters()) counts->retiredBuffers += entry->faceIndexType ? 5 : 4;
        return retired;
    }), entries_.end());
}

void DisplayCache::setMatrices(const QMatrix4x4 &projection, const QMatrix4x4 &modelView) {
    projection_ = projection;
    modelView_ = modelView;
    faceMatricesDirty_ = true;
    lineMatricesDirty_ = true;
}
void DisplayCache::setLighting(const Lighting &lighting) {
    lighting_ = lighting;
    lightingDirty_ = true;
}
void DisplayCache::setClipPlane(const QVector4D &plane, bool enabled) {
    clipPlane_ = plane;
    clipEnabled_ = enabled;
}
DisplayCache::Entry &DisplayCache::get(const BodyDisplay &display) {
    for (const auto &entry : entries_)
        if (entry->source.vertices.storageKey() == display.vertices.storageKey()
            && entry->source.normals.storageKey() == display.normals.storageKey()
            && entry->source.edges.constData() == display.edges.constData()) {
            if (auto *counts = RenderMeasurement::counters()) ++counts->meshHits;
            entry->used = frame_;
            return *entry;
        }
    if (auto *counts = RenderMeasurement::counters()) ++counts->meshMisses;
    auto entry = std::make_unique<Entry>();
    entry->source = display;
    entry->used = frame_;
    QVector<QVector3D> lines;
    QVector<GLuint> lineIndices;
    for (const auto &edge : display.edges) {
        if (edge.size() < 2) continue;
        for (const QVector3D &point : edge) {
            lineIndices.append(GLuint(lines.size()));
            lines.append(point);
        }
        lineIndices.append(std::numeric_limits<GLuint>::max());
    }
    entry->lineIndicesCount = int(lineIndices.size());
    const auto upload = [](QOpenGLBuffer &buffer, const void *data, quint64 bytes) {
        if (bytes > std::numeric_limits<int>::max() || !buffer.create() || !buffer.bind()) return false;
        buffer.setUsagePattern(QOpenGLBuffer::StaticDraw);
        buffer.allocate(data, int(bytes));
        const bool ok = buffer.size() == int(bytes);
        buffer.release();
        if (!ok) return false;
        if (auto *counts = RenderMeasurement::counters()) {
            if (buffer.type() == QOpenGLBuffer::IndexBuffer) ++counts->indexBuffers;
            else ++counts->vertexBuffers;
            counts->staticMeshBytes += bytes;
        }
        return true;
    };
    const auto uploadArray = [&](QOpenGLBuffer &buffer, const auto &array) {
        return upload(buffer, array.constData(), array.size() * sizeof(*array.constData()));
    };
    const auto view = GpuFaceView::from(display.vertices, display.normals);
    if (view.indices) {
        entry->faceIndexType = view.width == 2 ? GL_UNSIGNED_SHORT : GL_UNSIGNED_INT;
        const auto bytes = view.points * sizeof(QVector3D);
        entry->ready = view.corners <= std::numeric_limits<GLsizei>::max()
            && upload(entry->positions, view.positions, bytes)
            && upload(entry->normals, view.normals, bytes)
            && upload(entry->faceIndices, view.indices, view.indexBytes());
    } else {
        entry->ready = uploadArray(entry->positions, display.vertices.expanded())
            && uploadArray(entry->normals, display.normals.expanded());
    }
    entry->ready = entry->ready && uploadArray(entry->lines, lines) && uploadArray(entry->lineIndices, lineIndices);
    if (entry->ready && ensureShaders()) {
        entry->faceArray.create();
        entry->lineArray.create();
        if (entry->faceArray.isCreated()) {
            QOpenGLVertexArrayObject::Binder array(&entry->faceArray);
            faceShader_->bind();
            if (entry->faceIndexType) entry->ready = entry->faceIndices.bind();
            entry->positions.bind();
            faceShader_->enableAttributeArray(0);
            faceShader_->setAttributeBuffer(0, GL_FLOAT, 0, 3, sizeof(QVector3D));
            entry->normals.bind();
            faceShader_->enableAttributeArray(1);
            faceShader_->setAttributeBuffer(1, GL_FLOAT, 0, 3, sizeof(QVector3D));
            entry->normals.release();
            faceShader_->release();
        }
        if (entry->lineArray.isCreated()) {
            QOpenGLVertexArrayObject::Binder array(&entry->lineArray);
            lineShader_->bind();
            entry->lines.bind();
            lineShader_->enableAttributeArray(0);
            lineShader_->setAttributeBuffer(0, GL_FLOAT, 0, 3, sizeof(QVector3D));
            entry->lines.release();
            lineShader_->release();
        }
    }
    entries_.push_back(std::move(entry));
    return *entries_.back();
}

bool DisplayCache::ensureShaders() {
    if (shadersTried_) return faceShader_ && lineShader_;
    shadersTried_ = true;
    if (!QOpenGLContext::currentContext()) return false;
    const char *faceVertex = R"(
#version 330 core
layout(location = 0) in vec3 position;
layout(location = 1) in vec3 normal;
uniform mat4 modelView;
uniform mat4 projection;
uniform mat3 normalMatrix;
uniform bool useInstances;
uniform mat4 instances[64];
uniform vec4 clipPlane;
uniform bool clipEnabled;
out vec3 eyePosition;
out vec3 eyeNormal;
void main() {
    mat4 object = useInstances ? instances[gl_InstanceID] : mat4(1.0);
    vec4 world = object * vec4(position, 1.0);
    vec4 eye = modelView * world;
    eyePosition = eye.xyz;
    eyeNormal = normalize(normalMatrix * mat3(object) * normal);
    gl_Position = projection * eye;
    gl_ClipDistance[0] = clipEnabled ? dot(clipPlane, world) : 1.0;
}
)";
    const char *faceFragment = R"(
#version 330 core
in vec3 eyePosition;
in vec3 eyeNormal;
uniform vec4 baseColor;
uniform vec4 ambient;
uniform vec4 emission;
uniform vec4 lightPosition[4];
uniform vec4 lightColor[4];
uniform vec4 lightRectangle[4];
uniform int lightEnabled[4];
uniform bool lightingEnabled;
uniform vec4 specularColor;
uniform float shininess;
uniform bool zebra;
uniform float zebraFrequency;
uniform float zebraAngle;
out vec4 fragmentColor;

float rectangleReflection(vec3 position, vec3 ray, vec3 center, vec4 panel) {
    float z = max(abs(ray.z), 0.0001);
    float t = (center.z - position.z) * (ray.z < 0.0 ? -1.0 : 1.0) / z;
    vec2 delta = position.xy + t * ray.xy - center.xy;
    vec2 localPoint = vec2(dot(delta, panel.zw), dot(delta, vec2(-panel.w, panel.z)));
    vec2 uv = abs(localPoint / panel.xy);
    float edge = max(uv.x, uv.y);
    float aa = clamp(fwidth(edge), 0.002, 0.10);
    return (1.0 - smoothstep(1.0 - aa, 1.0 + aa, edge))
        * step(0.0001, t) * step(0.0001, abs(ray.z));
}

void main() {
    if (!lightingEnabled) {
        fragmentColor = baseColor;
        return;
    }
    vec3 n = normalize(eyeNormal);
    // Le lamine sono visibili da entrambi i lati: illumina il lato osservato.
    if (!gl_FrontFacing) n = -n;
    if (zebra) {
        // Camera ortografica: direzione osservatore costante nello spazio occhio.
        vec3 reflected = reflect(vec3(0.0, 0.0, -1.0), n);
        float phase = dot(reflected.xy, vec2(cos(zebraAngle), sin(zebraAngle))) * zebraFrequency * 3.14159265;
        float stripe = sin(phase);
        float aa = max(fwidth(phase), 0.002);
        float value = mix(0.035, 0.97, smoothstep(-aa, aa, stripe));
        fragmentColor = vec4(vec3(value), baseColor.a);
        return;
    }
    vec3 rgb = ambient.rgb * baseColor.rgb + emission.rgb;
    // Il viewport usa una proiezione ortografica: i raggi non convergono
    // verso l'origine della camera, come accadrebbe in prospettiva.
    vec3 viewDirection = vec3(0.0, 0.0, 1.0);
    for (int i = 0; i < 4; ++i) {
        if (lightEnabled[i] == 0) continue;
        vec4 source = lightPosition[i];
        vec3 toLight = source.xyz - source.w * eyePosition;
        vec3 lightDirection = toLight * inversesqrt(max(dot(toLight, toLight), 1e-12));
        float diffuse = max(dot(n, lightDirection), 0.0);
        vec4 panel = lightRectangle[i];
        bool rectangle = panel.x > 0.0;
        rgb += diffuse * lightColor[i].rgb * baseColor.rgb * (rectangle ? 0.32 : 1.0);
        if (rectangle) {
            float gloss = rectangleReflection(eyePosition, reflect(-viewDirection, n), source.xyz, panel);
            rgb += gloss * lightColor[i].rgb * specularColor.rgb;
        } else if (diffuse > 0.0 && shininess > 0.0) {
            vec3 reflected = reflect(-lightDirection, n);
            rgb += pow(max(dot(reflected, viewDirection), 0.0), shininess) * lightColor[i].rgb * specularColor.rgb;
        }
    }
    fragmentColor = vec4(rgb, baseColor.a);
}
)";
    const char *lineVertex = R"(
#version 330 core
layout(location = 0) in vec3 position;
uniform mat4 modelViewProjection;
uniform bool useInstances;
uniform mat4 instances[64];
uniform vec4 clipPlane;
uniform bool clipEnabled;
void main() {
    mat4 object = useInstances ? instances[gl_InstanceID] : mat4(1.0);
    vec4 world = object * vec4(position, 1.0);
    gl_Position = modelViewProjection * world;
    gl_ClipDistance[0] = clipEnabled ? dot(clipPlane, world) : 1.0;
}
)";
    const char *lineFragment = R"(
#version 330 core
uniform vec4 color;
out vec4 fragmentColor;
void main() { fragmentColor = color; }
)";
    auto build = [](const char *vertex, const char *fragment) {
        auto program = std::make_unique<QOpenGLShaderProgram>();
        if (!program->addShaderFromSourceCode(QOpenGLShader::Vertex, vertex)
            || !program->addShaderFromSourceCode(QOpenGLShader::Fragment, fragment)
            || !program->link()) return std::unique_ptr<QOpenGLShaderProgram>();
        return program;
    };
    faceShader_ = build(faceVertex, faceFragment);
    lineShader_ = build(lineVertex, lineFragment);
    if (!faceShader_ || !lineShader_) {
        faceShader_.reset();
        lineShader_.reset();
        return false;
    }
    faceMatricesDirty_ = true;
    lineMatricesDirty_ = true;
    lightingDirty_ = true;
    return true;
}

bool DisplayCache::shaderAvailable() { return ensureShaders(); }

void DisplayCache::setFaceUniforms() {
    faceShader_->bind();
    if (faceMatricesDirty_) {
        faceShader_->setUniformValue("modelView", modelView_);
        faceShader_->setUniformValue("projection", projection_);
        faceShader_->setUniformValue("normalMatrix", modelView_.normalMatrix());
        faceMatricesDirty_ = false;
    }
    faceShader_->setUniformValue("clipPlane", clipPlane_);
    faceShader_->setUniformValue("clipEnabled", clipEnabled_);
    faceShader_->setUniformValue("baseColor", color_);
    faceShader_->setUniformValue("lightingEnabled", lightingEnabled_);
    faceShader_->setUniformValue("zebra", zebra_);
    faceShader_->setUniformValue("zebraFrequency", zebraFrequency_);
    faceShader_->setUniformValue("zebraAngle", zebraAngle_);
    faceShader_->setUniformValue("emission", emission_);
    if (lightingDirty_) {
        faceShader_->setUniformValue("ambient", lighting_.ambient);
        faceShader_->setUniformValue("specularColor", lighting_.specular);
        faceShader_->setUniformValue("shininess", lighting_.shininess);
        faceShader_->setUniformValueArray("lightPosition", lighting_.positions.data(), 4);
        faceShader_->setUniformValueArray("lightColor", lighting_.colors.data(), 4);
        faceShader_->setUniformValueArray("lightEnabled", lighting_.enabled.data(), 4);
        faceShader_->setUniformValueArray("lightRectangle", lighting_.rectangles.data(), 4);
        lightingDirty_ = false;
    }
}

void DisplayCache::faces(const BodyDisplay &display) {
    if (display.vertices.isEmpty()) return;
    Entry &entry = get(display);
    if (!entry.ready || !entry.faceArray.isCreated() || !ensureShaders()) return;
    setFaceUniforms();
    faceShader_->setUniformValue("useInstances", false);
    {
        QOpenGLVertexArrayObject::Binder array(&entry.faceArray);
        auto *functions = QOpenGLContext::currentContext()->functions();
        if (entry.faceIndexType)
            functions->glDrawElements(GL_TRIANGLES, int(display.vertices.size()), entry.faceIndexType, nullptr);
        else functions->glDrawArrays(GL_TRIANGLES, 0, int(display.vertices.size()));
        if (auto *counts = RenderMeasurement::counters()) {
            ++counts->drawCalls;
            counts->submittedTriangles += std::uint64_t(display.vertices.size() / 3);
        }
    }
    faceShader_->release();
}

void DisplayCache::edges(const BodyDisplay &display) {
    if (display.edges.isEmpty()) return;
    Entry &entry = get(display);
    if (!entry.ready || !entry.lineArray.isCreated() || !ensureShaders()) return;
    lineShader_->bind();
    if (lineMatricesDirty_) {
        lineShader_->setUniformValue("modelViewProjection", projection_ * modelView_);
        lineMatricesDirty_ = false;
    }
    lineShader_->setUniformValue("color", color_);
    lineShader_->setUniformValue("clipPlane", clipPlane_);
    lineShader_->setUniformValue("clipEnabled", clipEnabled_);
    lineShader_->setUniformValue("useInstances", false);
    {
        QOpenGLVertexArrayObject::Binder array(&entry.lineArray);
        entry.lineIndices.bind();
        glEnable(GL_PRIMITIVE_RESTART);
        setPrimitiveRestartIndex(std::numeric_limits<GLuint>::max());
        QOpenGLContext::currentContext()->functions()->glDrawElements(GL_LINE_STRIP, entry.lineIndicesCount, GL_UNSIGNED_INT, nullptr);
        if (auto *counts = RenderMeasurement::counters()) {
            ++counts->drawCalls;
        }
        glDisable(GL_PRIMITIVE_RESTART);
        entry.lineIndices.release();
    }
    lineShader_->release();
}

void DisplayCache::instancedFaces(const BodyDisplay &display, const QVector<QMatrix4x4> &transforms) {
    if (transforms.isEmpty()) return;
    Entry &entry = get(display);
    if (!entry.ready || !entry.faceArray.isCreated() || !ensureShaders()) return;
    setFaceUniforms();
    faceShader_->setUniformValue("useInstances", true);
    QOpenGLExtraFunctions *functions = QOpenGLContext::currentContext()->extraFunctions();
    QOpenGLVertexArrayObject::Binder array(&entry.faceArray);
    for (int first = 0; first < transforms.size(); first += 64) {
        const int count = qMin(64, transforms.size() - first);
        faceShader_->setUniformValueArray("instances", transforms.constData() + first, count);
        if (entry.faceIndexType)
            functions->glDrawElementsInstanced(GL_TRIANGLES, int(display.vertices.size()), entry.faceIndexType, nullptr, count);
        else functions->glDrawArraysInstanced(GL_TRIANGLES, 0, int(display.vertices.size()), count);
        if (auto *counts = RenderMeasurement::counters()) {
            ++counts->drawCalls;
            counts->submittedTriangles += std::uint64_t(display.vertices.size() / 3) * count;
        }
    }
    faceShader_->setUniformValue("useInstances", false);
    faceShader_->release();
}

void DisplayCache::instancedEdges(const BodyDisplay &display, const QVector<QMatrix4x4> &transforms) {
    if (transforms.isEmpty()) return;
    Entry &entry = get(display);
    if (!entry.ready || !entry.lineArray.isCreated() || !ensureShaders()) return;
    lineShader_->bind();
    if (lineMatricesDirty_) {
        lineShader_->setUniformValue("modelViewProjection", projection_ * modelView_);
        lineMatricesDirty_ = false;
    }
    lineShader_->setUniformValue("color", color_);
    lineShader_->setUniformValue("clipPlane", clipPlane_);
    lineShader_->setUniformValue("clipEnabled", clipEnabled_);
    lineShader_->setUniformValue("useInstances", true);
    QOpenGLExtraFunctions *functions = QOpenGLContext::currentContext()->extraFunctions();
    QOpenGLVertexArrayObject::Binder array(&entry.lineArray);
    for (int first = 0; first < transforms.size(); first += 64) {
        const int count = qMin(64, transforms.size() - first);
        lineShader_->setUniformValueArray("instances", transforms.constData() + first, count);
        entry.lineIndices.bind();
        glEnable(GL_PRIMITIVE_RESTART);
        setPrimitiveRestartIndex(std::numeric_limits<GLuint>::max());
        functions->glDrawElementsInstanced(GL_LINE_STRIP, entry.lineIndicesCount, GL_UNSIGNED_INT, nullptr, count);
        if (auto *counts = RenderMeasurement::counters()) {
            ++counts->drawCalls;
        }
        glDisable(GL_PRIMITIVE_RESTART);
        entry.lineIndices.release();
    }
    lineShader_->setUniformValue("useInstances", false);
    lineShader_->release();
}

void DisplayCache::pickingFaces(const BodyDisplay &display, const QVector4D &identifierColor) {
    if (display.vertices.isEmpty()) return;
    Entry &entry = get(display);
    if (!entry.ready || !entry.faceArray.isCreated() || !ensureShaders()) return;
    faceShader_->bind();
    if (faceMatricesDirty_) {
        faceShader_->setUniformValue("modelView", modelView_);
        faceShader_->setUniformValue("projection", projection_);
        faceShader_->setUniformValue("normalMatrix", modelView_.normalMatrix());
        faceMatricesDirty_ = false;
    }
    faceShader_->setUniformValue("clipPlane", QVector4D());
    faceShader_->setUniformValue("clipEnabled", false);
    faceShader_->setUniformValue("baseColor", identifierColor);
    faceShader_->setUniformValue("lightingEnabled", false);
    faceShader_->setUniformValue("useInstances", false);
    {
        QOpenGLVertexArrayObject::Binder array(&entry.faceArray);
        auto *functions = QOpenGLContext::currentContext()->functions();
        if (entry.faceIndexType)
            functions->glDrawElements(GL_TRIANGLES, int(display.vertices.size()), entry.faceIndexType, nullptr);
        else functions->glDrawArrays(GL_TRIANGLES, 0, int(display.vertices.size()));
        if (auto *counts = RenderMeasurement::counters()) {
            ++counts->drawCalls;
        }
    }
    faceShader_->release();
}

void DisplayCache::pickingInstancedFaces(const BodyDisplay &display, const QVector<QMatrix4x4> &transforms,
                                         const QVector4D &identifierColor) {
    if (display.vertices.isEmpty() || transforms.isEmpty()) return;
    Entry &entry = get(display);
    if (!entry.ready || !entry.faceArray.isCreated() || !ensureShaders()) return;
    faceShader_->bind();
    if (faceMatricesDirty_) {
        faceShader_->setUniformValue("modelView", modelView_);
        faceShader_->setUniformValue("projection", projection_);
        faceShader_->setUniformValue("normalMatrix", modelView_.normalMatrix());
        faceMatricesDirty_ = false;
    }
    faceShader_->setUniformValue("clipPlane", QVector4D());
    faceShader_->setUniformValue("clipEnabled", false);
    faceShader_->setUniformValue("baseColor", identifierColor);
    faceShader_->setUniformValue("lightingEnabled", false);
    faceShader_->setUniformValue("useInstances", true);
    QOpenGLExtraFunctions *functions = QOpenGLContext::currentContext()->extraFunctions();
    QOpenGLVertexArrayObject::Binder array(&entry.faceArray);
    for (int first = 0; first < transforms.size(); first += 64) {
        const int count = qMin(64, transforms.size() - first);
        faceShader_->setUniformValueArray("instances", transforms.constData() + first, count);
        if (entry.faceIndexType)
            functions->glDrawElementsInstanced(GL_TRIANGLES, int(display.vertices.size()), entry.faceIndexType, nullptr, count);
        else functions->glDrawArraysInstanced(GL_TRIANGLES, 0, int(display.vertices.size()), count);
        if (auto *counts = RenderMeasurement::counters()) {
            ++counts->drawCalls;
        }
    }
    faceShader_->setUniformValue("useInstances", false);
    faceShader_->release();
}

void DisplayCache::displayFaces(const BodyDisplay &display) {
    if (display.instancedBase && !display.instanceTransforms.isEmpty())
        instancedFaces(*display.instancedBase, display.instanceTransforms);
    else faces(display);
}

void DisplayCache::displayEdges(const BodyDisplay &display) {
    if (display.instancedBase && !display.instanceTransforms.isEmpty())
        instancedEdges(*display.instancedBase, display.instanceTransforms);
    else edges(display);
}

void DisplayCache::outline(const BodyDisplay &display, bool curve, const QColor &color, float width) {
    setLightingEnabled(false);
    setColor(QVector4D(float(color.redF()), float(color.greenF()), float(color.blueF()), 1.0f));
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    // Una curva non ha una sagoma di facce: lo stencil e il doppio passaggio
    // servono solo ai corpi. Evidenziarla direttamente evita lavoro inutile
    // durante la navigazione con un'elica selezionata.
    if (curve) {
        glLineWidth(width);
        displayEdges(display);
        glDepthMask(GL_TRUE);
        glEnable(GL_DEPTH_TEST);
        glLineWidth(1.0f);
        return;
    }
    glEnable(GL_STENCIL_TEST);
    glClear(GL_STENCIL_BUFFER_BIT);
    glStencilFunc(GL_ALWAYS, 1, 0xFF);
    glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    displayFaces(display);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glStencilFunc(GL_NOTEQUAL, 1, 0xFF);
    glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
    glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
    glLineWidth(width);
    displayFaces(display);
    displayEdges(display);
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    glDisable(GL_STENCIL_TEST);
    glDepthMask(GL_TRUE);
    glEnable(GL_DEPTH_TEST);
    glLineWidth(1.0f);
}

}
