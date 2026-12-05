#include "cad_render_metrics.h"
#include "cad_overlay_renderer.h"

#include <QOpenGLContext>
#include <QOpenGLExtraFunctions>
#include <QOpenGLFunctions>
#include <cstddef>
#include <limits>

namespace ForgeCad {
namespace {
GLushort nativeLineWidthMax() {
    auto *context = QOpenGLContext::currentContext();
    auto *gl = context->functions();
    if (!context->isOpenGLES() && context->format().majorVersion() >= 3) {
        GLint flags = 0;
        gl->glGetIntegerv(GL_CONTEXT_FLAGS, &flags);
        // Il range puo' includere 2 anche se il profilo forward compatible lo rifiuta.
        if (flags & GL_CONTEXT_FLAG_FORWARD_COMPATIBLE_BIT) return 1;
    }

    GLfloat range[] = {1.0f, 1.0f};
    gl->glGetFloatv(GL_ALIASED_LINE_WIDTH_RANGE, range);
    // Le linee aliased usano larghezze intere, con 1 sempre disponibile.
    return GLushort(qBound(1.0f, range[1], float(std::numeric_limits<GLushort>::max())));
}
}

void OverlayRenderer::clear() {
    if (array_.isCreated()) array_.destroy();
    if (texturedArray_.isCreated()) texturedArray_.destroy();
    if (buffer_.isCreated()) buffer_.destroy();
    shader_.reset();
    wideShader_.reset();
    tried_ = false;
    triedWide_ = false;
    nativeLineWidthMax_ = 1;
}

bool OverlayRenderer::ensureReady() {
    if (tried_) return shader_ && array_.isCreated() && buffer_.isCreated();
    tried_ = true;
    if (!QOpenGLContext::currentContext()) return false;
    nativeLineWidthMax_ = nativeLineWidthMax();
    shader_ = std::make_unique<QOpenGLShaderProgram>();
    static const char *vertex = R"(
#version 330 core
layout(location = 0) in vec3 position;
layout(location = 1) in vec4 vertexColor;
uniform mat4 modelViewProjection;
uniform bool useInstances;
uniform mat4 instances[64];
uniform vec4 clipPlane;
uniform bool clipEnabled;
out vec4 color;
out vec2 screenDirectionSeed;
void main() {
    mat4 object = useInstances ? instances[gl_InstanceID] : mat4(1.0);
    vec4 world = object * vec4(position, 1.0);
    gl_Position = modelViewProjection * world;
    gl_ClipDistance[0] = clipEnabled ? dot(clipPlane, world) : 1.0;
    color = vertexColor;
    screenDirectionSeed = position.xy;
}
)";
    static const char *fragment = R"(
#version 330 core
in vec4 color;
in vec2 screenDirectionSeed;
uniform bool stippleEnabled;
uniform uint stipplePattern;
uniform int stippleFactor;
uniform bool hatchEnabled;
out vec4 fragmentColor;
void main() {
    if (stippleEnabled) {
        float coordinate = gl_FragCoord.x + gl_FragCoord.y;
        uint bit = uint(floor(coordinate / float(max(stippleFactor, 1)))) & 15u;
        if ((stipplePattern & (1u << bit)) == 0u) discard;
    }
    if (hatchEnabled) {
        int stripe = (int(floor(gl_FragCoord.x)) + int(floor(gl_FragCoord.y))) & 7;
        if (stripe >= 3) discard;
    }
    fragmentColor = color;
}
)";
    if (!shader_->addShaderFromSourceCode(QOpenGLShader::Vertex, vertex)
        || !shader_->addShaderFromSourceCode(QOpenGLShader::Fragment, fragment)
        || !shader_->link() || !buffer_.create() || !array_.create() || !texturedArray_.create()) {
        clear();
        tried_ = true;
        return false;
    }
    QOpenGLVertexArrayObject::Binder array(&array_);
    buffer_.bind();
    shader_->bind();
    shader_->enableAttributeArray(0);
    shader_->setAttributeBuffer(0, GL_FLOAT, offsetof(OverlayVertex, position), 3, sizeof(OverlayVertex));
    shader_->enableAttributeArray(1);
    shader_->setAttributeBuffer(1, GL_FLOAT, offsetof(OverlayVertex, color), 4, sizeof(OverlayVertex));
    shader_->release();
    buffer_.release();
    return true;
}

bool OverlayRenderer::available() { return ensureReady(); }

bool OverlayRenderer::ensureWideReady() {
    if (triedWide_) return bool(wideShader_);
    triedWide_ = true;
    if (!ensureReady()) return false;
    wideShader_ = std::make_unique<QOpenGLShaderProgram>();
    static const char *vertex = R"(
#version 330 core
layout(location = 0) in vec3 position;
layout(location = 1) in vec4 vertexColor;
uniform mat4 modelViewProjection;
uniform vec4 clipPlane;
uniform bool clipEnabled;
out vec4 lineColor;
out float lineClipDistance;
void main() {
    vec4 world = vec4(position, 1.0);
    gl_Position = modelViewProjection * world;
    lineColor = vertexColor;
    lineClipDistance = clipEnabled ? dot(clipPlane, world) : 1.0;
}
)";
    static const char *geometry = R"(
#version 330 core
layout(lines) in;
layout(triangle_strip, max_vertices = 4) out;
in vec4 lineColor[];
in float lineClipDistance[];
out vec4 color;
uniform vec2 viewportSize;
uniform float lineWidthPixels;
void emitLineVertex(vec4 position, vec2 offset, vec4 vertexColor, float clipDistance) {
    gl_Position = position;
    gl_Position.xy += offset * position.w;
    gl_ClipDistance[0] = clipDistance;
    color = vertexColor;
    EmitVertex();
}
void main() {
    vec2 a = gl_in[0].gl_Position.xy / gl_in[0].gl_Position.w;
    vec2 b = gl_in[1].gl_Position.xy / gl_in[1].gl_Position.w;
    vec2 deltaPixels = (b - a) * 0.5 * viewportSize;
    float lengthPixels = length(deltaPixels);
    if (lengthPixels < 0.01) return;
    vec2 direction = deltaPixels / lengthPixels;
    vec2 normal = vec2(-direction.y, direction.x);
    float halfWidth = max(0.5, 0.5 * lineWidthPixels);
    vec2 side = normal * halfWidth * 2.0 / viewportSize;
    vec4 p0 = gl_in[0].gl_Position;
    vec4 p1 = gl_in[1].gl_Position;
    emitLineVertex(p0,  side, lineColor[0], lineClipDistance[0]);
    emitLineVertex(p0, -side, lineColor[0], lineClipDistance[0]);
    emitLineVertex(p1,  side, lineColor[1], lineClipDistance[1]);
    emitLineVertex(p1, -side, lineColor[1], lineClipDistance[1]);
    EndPrimitive();
}
)";
    static const char *fragment = R"(
#version 330 core
in vec4 color;
out vec4 fragmentColor;
void main() { fragmentColor = color; }
)";
    if (!wideShader_->addShaderFromSourceCode(QOpenGLShader::Vertex, vertex)
        || !wideShader_->addShaderFromSourceCode(QOpenGLShader::Geometry, geometry)
        || !wideShader_->addShaderFromSourceCode(QOpenGLShader::Fragment, fragment)
        || !wideShader_->link()) {
        wideShader_.reset();
        return false;
    }
    return true;
}

void OverlayRenderer::setMatrices(const QMatrix4x4 &projection, const QMatrix4x4 &modelView) {
    projection_ = projection;
    modelView_ = modelView;
}
void OverlayRenderer::setClipPlane(const QVector4D &plane, bool enabled) {
    clipPlane_ = plane;
    clipEnabled_ = enabled;
}
void OverlayRenderer::setStipple(bool enabled, quint16 pattern, int factor) {
    stippleEnabled_ = enabled;
    stipplePattern_ = pattern;
    stippleFactor_ = qMax(1, factor);
}

void OverlayRenderer::draw(GLenum primitive, const QVector<OverlayVertex> &vertices) {
    if (vertices.isEmpty() || !ensureReady()) return;
    shader_->bind();
    shader_->setUniformValue("modelViewProjection", projection_ * modelView_);
    shader_->setUniformValue("clipPlane", clipPlane_);
    shader_->setUniformValue("clipEnabled", clipEnabled_);
    shader_->setUniformValue("useInstances", false);
    shader_->setUniformValue("stippleEnabled", stippleEnabled_);
    // L'overload GLuint di QOpenGLShaderProgram usa glUniform1i; qui GLSL richiede uint.
    QOpenGLContext::currentContext()->extraFunctions()->glUniform1ui(
        shader_->uniformLocation("stipplePattern"), GLuint(stipplePattern_));
    shader_->setUniformValue("stippleFactor", stippleFactor_);
    shader_->setUniformValue("hatchEnabled", hatchEnabled_);
    QOpenGLVertexArrayObject::Binder array(&array_);
    buffer_.bind();
    buffer_.setUsagePattern(QOpenGLBuffer::DynamicDraw);
    buffer_.allocate(vertices.constData(), int(vertices.size() * sizeof(OverlayVertex)));
    if (auto *counts = RenderMeasurement::counters())
        counts->dynamicVertexBytes += std::uint64_t(vertices.size()) * sizeof(OverlayVertex);
    QOpenGLContext::currentContext()->functions()->glDrawArrays(primitive, 0, vertices.size());
    if (auto *counts = RenderMeasurement::counters()) ++counts->drawCalls;
    buffer_.release();
    shader_->release();
}

void OverlayRenderer::draw(GLenum primitive, const QVector<QVector3D> &positions, const QVector4D &color) {
    QVector<OverlayVertex> vertices;
    vertices.reserve(positions.size());
    for (const QVector3D &position : positions) vertices.push_back({position, color});
    draw(primitive, vertices);
}

void OverlayRenderer::drawWideLineStrip(const QVector<QVector3D> &positions, const QVector4D &color,
                                        float widthPixels) {
    QVector<OverlayVertex> vertices;
    vertices.reserve(positions.size());
    for (const QVector3D &position : positions) vertices.push_back({position, color});
    drawWideLines(GL_LINE_STRIP, vertices, widthPixels);
}

void OverlayRenderer::drawWideLines(GLenum primitive, const QVector<OverlayVertex> &vertices, float widthPixels) {
    if (vertices.size() < 2 || !QOpenGLContext::currentContext() || !ensureReady()) return;
    const float nativeWidth = qBound(1.0f, widthPixels, float(nativeLineWidthMax_));
    if ((primitive == GL_LINES && widthPixels == nativeWidth) || !ensureWideReady()) {
        GLfloat previousWidth = 1.0f;
        glGetFloatv(GL_LINE_WIDTH, &previousWidth);
        glLineWidth(nativeWidth);
        draw(primitive, vertices);
        glLineWidth(previousWidth);
        return;
    }
    GLint viewport[4] = {0, 0, 1, 1};
    glGetIntegerv(GL_VIEWPORT, viewport);
    wideShader_->bind();
    wideShader_->setUniformValue("modelViewProjection", projection_ * modelView_);
    wideShader_->setUniformValue("clipPlane", clipPlane_);
    wideShader_->setUniformValue("clipEnabled", clipEnabled_);
    wideShader_->setUniformValue("viewportSize", QVector2D(float(qMax(1, viewport[2])), float(qMax(1, viewport[3]))));
    wideShader_->setUniformValue("lineWidthPixels", qMax(1.0f, widthPixels));
    QOpenGLVertexArrayObject::Binder array(&array_);
    buffer_.bind();
    buffer_.setUsagePattern(QOpenGLBuffer::DynamicDraw);
    buffer_.allocate(vertices.constData(), int(vertices.size() * sizeof(OverlayVertex)));
    if (auto *counts = RenderMeasurement::counters())
        counts->dynamicVertexBytes += std::uint64_t(vertices.size()) * sizeof(OverlayVertex);
    QOpenGLContext::currentContext()->functions()->glDrawArrays(primitive, 0, vertices.size());
    if (auto *counts = RenderMeasurement::counters()) ++counts->drawCalls;
    buffer_.release();
    wideShader_->release();
}

void OverlayRenderer::drawInstanced(GLenum primitive, const QVector<QVector3D> &positions, const QVector4D &color,
                                    const QVector<QMatrix4x4> &transforms) {
    if (positions.isEmpty() || transforms.isEmpty() || !ensureReady()) return;
    QVector<OverlayVertex> vertices;
    vertices.reserve(positions.size());
    for (const QVector3D &position : positions) vertices.push_back({position, color});
    shader_->bind();
    shader_->setUniformValue("modelViewProjection", projection_ * modelView_);
    shader_->setUniformValue("clipPlane", clipPlane_);
    shader_->setUniformValue("clipEnabled", clipEnabled_);
    shader_->setUniformValue("stippleEnabled", stippleEnabled_);
    // L'overload GLuint di QOpenGLShaderProgram usa glUniform1i; qui GLSL richiede uint.
    QOpenGLContext::currentContext()->extraFunctions()->glUniform1ui(
        shader_->uniformLocation("stipplePattern"), GLuint(stipplePattern_));
    shader_->setUniformValue("stippleFactor", stippleFactor_);
    shader_->setUniformValue("hatchEnabled", hatchEnabled_);
    shader_->setUniformValue("useInstances", true);
    QOpenGLVertexArrayObject::Binder array(&array_);
    buffer_.bind();
    buffer_.setUsagePattern(QOpenGLBuffer::DynamicDraw);
    buffer_.allocate(vertices.constData(), int(vertices.size() * sizeof(OverlayVertex)));
    if (auto *counts = RenderMeasurement::counters())
        counts->dynamicVertexBytes += std::uint64_t(vertices.size()) * sizeof(OverlayVertex);
    QOpenGLExtraFunctions *functions = QOpenGLContext::currentContext()->extraFunctions();
    for (int first = 0; first < transforms.size(); first += 64) {
        const int count = qMin(64, transforms.size() - first);
        shader_->setUniformValueArray("instances", transforms.constData() + first, count);
        functions->glDrawArraysInstanced(primitive, 0, vertices.size(), count);
        if (auto *counts = RenderMeasurement::counters()) ++counts->drawCalls;
    }
    shader_->setUniformValue("useInstances", false);
    buffer_.release();
    shader_->release();
}

void OverlayRenderer::drawTextured(QOpenGLShaderProgram &shader, GLenum primitive,
                                   const QVector<TexturedOverlayVertex> &vertices) {
    if (vertices.isEmpty() || !ensureReady()) return;
    shader.bind();
    QOpenGLVertexArrayObject::Binder array(&texturedArray_);
    buffer_.bind();
    buffer_.setUsagePattern(QOpenGLBuffer::DynamicDraw);
    buffer_.allocate(vertices.constData(), int(vertices.size() * sizeof(TexturedOverlayVertex)));
    if (auto *counts = RenderMeasurement::counters())
        counts->dynamicVertexBytes += std::uint64_t(vertices.size()) * sizeof(TexturedOverlayVertex);
    shader.enableAttributeArray(0);
    shader.setAttributeBuffer(0, GL_FLOAT, offsetof(TexturedOverlayVertex, position), 3, sizeof(TexturedOverlayVertex));
    shader.enableAttributeArray(1);
    shader.setAttributeBuffer(1, GL_FLOAT, offsetof(TexturedOverlayVertex, texCoord), 2, sizeof(TexturedOverlayVertex));
    QOpenGLContext::currentContext()->functions()->glDrawArrays(primitive, 0, vertices.size());
    if (auto *counts = RenderMeasurement::counters()) ++counts->drawCalls;
    buffer_.release();
}

}
