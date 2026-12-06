// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The Qt Quick items of a shader leg that Qt declares only in private headers
// (ShaderEffectSource, HoverHandler), made from QML through QQmlComponent and
// driven through their QML properties. This keeps the library off the private
// Qt Quick API for them.

#include "surfaceanimator_p.h"

#include <PhosphorRendering/ShaderEffect.h>

#include <QLoggingCategory>
#include <QPointF>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QVariantMap>

namespace PhosphorAnimationLayer {

namespace detail {

namespace {

const QString kCaptureName = QStringLiteral("phosphorAnimationCapture");
const QString kHoverName = QStringLiteral("phosphorAnimationHover");

// shaderMouse is the value that iMouse gets: the cursor in item-local pixels
// while the cursor is over the shader item, and the (-1, -1) off-region
// sentinel of the GLSL contract after it leaves. `parent` is the shader item.
constexpr const char kCaptureQml[] =
    "import QtQuick\n"
    "ShaderEffectSource { objectName: \"phosphorAnimationCapture\" }\n";
constexpr const char kHoverQml[] =
    "import QtQuick\n"
    "HoverHandler {\n"
    "    objectName: \"phosphorAnimationHover\"\n"
    "    readonly property point shaderMouse: hovered ? point.position"
    " : Qt.point(-1, -1)\n"
    "    onShaderMouseChanged: parent.iMouse = shaderMouse\n"
    "}\n";

/// The QML engine that owns @p item or the nearest ancestor that has one.
/// Every consumer declares its anchor in QML, so the anchor itself has one.
QQmlEngine* engineFor(QQuickItem* item)
{
    for (QQuickItem* it = item; it; it = it->parentItem()) {
        if (QQmlEngine* engine = qmlEngine(it)) {
            return engine;
        }
    }
    if (item && item->window()) {
        return qmlEngine(item->window());
    }
    return nullptr;
}

/// The component named @p name in @p engine, compiled once per engine. The
/// engine owns it, so it goes with the engine.
QQmlComponent* componentFor(QQmlEngine* engine, const QString& name, const char* qml)
{
    auto* component = engine->findChild<QQmlComponent*>(name, Qt::FindDirectChildrenOnly);
    if (!component) {
        component = new QQmlComponent(engine, engine);
        component->setObjectName(name);
        component->setData(QByteArray(qml), QUrl());
    }
    if (!component->isReady()) {
        qCWarning(lcSurfaceAnimator) << "cannot make" << name << component->errors();
        return nullptr;
    }
    return component;
}

QObject* create(QQuickItem* anchor, const QString& name, const char* qml, const QVariantMap& initialProperties)
{
    QQmlEngine* engine = engineFor(anchor);
    if (!engine) {
        qCWarning(lcSurfaceAnimator).nospace()
            << "No QML engine owns shader anchor " << anchor << ". The shader leg runs without " << name << ".";
        return nullptr;
    }
    QQmlComponent* component = componentFor(engine, name, qml);
    if (!component) {
        return nullptr;
    }
    QObject* object = component->createWithInitialProperties(initialProperties);
    if (!object) {
        qCWarning(lcSurfaceAnimator) << "cannot make" << name << component->errors();
        return nullptr;
    }
    // The animator owns the object through its QObject parent, as it owned
    // the C++ objects that this replaces, never the JavaScript engine.
    QQmlEngine::setObjectOwnership(object, QQmlEngine::CppOwnership);
    return object;
}

void writeProperty(QObject* object, const char* name, const QVariant& value)
{
    if (!object->setProperty(name, value)) {
        qCWarning(lcSurfaceAnimator) << object << "has no property" << name;
    }
}

} // namespace

QQuickItem* createCaptureSource(QQuickItem* anchor, QQuickItem* parent, qreal offscreenCoord)
{
    const QVariantMap properties{
        {QStringLiteral("parent"), QVariant::fromValue(parent)},
        {QStringLiteral("sourceItem"), QVariant::fromValue(anchor)},
        {QStringLiteral("live"), true},
        {QStringLiteral("hideSource"), true},
        {QStringLiteral("width"), anchor->width()},
        {QStringLiteral("height"), anchor->height()},
        {QStringLiteral("x"), offscreenCoord},
        {QStringLiteral("y"), offscreenCoord},
    };
    auto* capture = qobject_cast<QQuickItem*>(create(anchor, kCaptureName, kCaptureQml, properties));
    if (capture) {
        capture->setParent(parent);
    }
    return capture;
}

QObject* createHoverTracker(QQuickItem* anchor, PhosphorRendering::ShaderEffect* shaderItem)
{
    // `parent` registers the handler with the shader item before the
    // component completes, as a handler declared inside an Item does, and
    // makes the shader item its QObject parent.
    return create(anchor, kHoverName, kHoverQml, {{QStringLiteral("parent"), QVariant::fromValue(shaderItem)}});
}

void setCaptureActive(QQuickItem* capture, bool active)
{
    writeProperty(capture, "live", active);
    writeProperty(capture, "hideSource", active);
}

void setCaptureSourceItem(QQuickItem* capture, QQuickItem* sourceItem)
{
    writeProperty(capture, "sourceItem", QVariant::fromValue(sourceItem));
}

bool isCaptureSource(const QQuickItem* item)
{
    return item->inherits("QQuickShaderEffectSource");
}

QPointF hoverTrackerPosition(const QQuickItem* shaderItem)
{
    const auto* hover = shaderItem->findChild<QObject*>(kHoverName, Qt::FindDirectChildrenOnly);
    return hover ? hover->property("shaderMouse").toPointF() : QPointF(-1.0, -1.0);
}

} // namespace detail

} // namespace PhosphorAnimationLayer
