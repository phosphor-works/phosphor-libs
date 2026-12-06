// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_surface_animator_capture.cpp
 * @brief The capture and hover paths of a SurfaceAnimator shader leg.
 *
 * A shader leg on an explicit `shaderAnchor` captures the anchor through a
 * Qt Quick ShaderEffectSource and tracks the cursor through a HoverHandler on
 * the shader item. These tests pin what the scene sees: the capture's
 * properties while a leg runs and after it parks, the geometry sync, the
 * iMouse values that hover gives, and the reuse wake. They read every item
 * through public API only (QObject properties and class names), so they hold
 * for any way the animator makes these items.
 */
#include "SurfaceAnimatorTestHarness.h"

#include <PhosphorRendering/ShaderEffect.h>

#include <QDir>
#include <QFile>
#include <QMouseEvent>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QTemporaryDir>

#include <memory>

namespace {

constexpr qreal kOffscreenCoord = -1.0e6;

/// The ShaderEffectSource siblings of @p anchor, in child order.
QList<QQuickItem*> captureSiblings(QQuickItem* anchor)
{
    QList<QQuickItem*> out;
    const auto siblings = anchor->parentItem()->childItems();
    for (QQuickItem* sibling : siblings) {
        if (sibling->inherits("QQuickShaderEffectSource")) {
            out.append(sibling);
        }
    }
    return out;
}

/// The animator's capture of @p anchor: the ShaderEffectSource sibling whose
/// sourceItem is the anchor. A parked capture keeps its sourceItem.
QQuickItem* captureOf(QQuickItem* anchor)
{
    const auto captures = captureSiblings(anchor);
    for (QQuickItem* capture : captures) {
        if (capture->property("sourceItem").value<QQuickItem*>() == anchor) {
            return capture;
        }
    }
    return nullptr;
}

PhosphorRendering::ShaderEffect* shaderItemBeside(QQuickItem* anchor)
{
    const auto siblings = anchor->parentItem()->childItems();
    for (QQuickItem* sibling : siblings) {
        if (auto* effect = qobject_cast<PhosphorRendering::ShaderEffect*>(sibling)) {
            return effect;
        }
    }
    return nullptr;
}

/// The HoverHandler that the animator put on @p shaderItem.
QObject* hoverHandlerOf(QQuickItem* shaderItem)
{
    const auto children = shaderItem->children();
    for (QObject* child : children) {
        if (child->inherits("QQuickHoverHandler")) {
            return child;
        }
    }
    return nullptr;
}

void sendMouseMove(QQuickWindow* window, const QPointF& scenePos)
{
    QMouseEvent move(QEvent::MouseMove, scenePos, scenePos, window->mapToGlobal(scenePos), Qt::NoButton, Qt::NoButton,
                     Qt::NoModifier);
    QCoreApplication::sendEvent(window, &move);
}

} // namespace

class TestSurfaceAnimatorCapture : public QObject
{
    Q_OBJECT

private:
    PhosphorProfileRegistry m_registry;
    QTemporaryDir m_packRoot;
    std::unique_ptr<PhosphorAnimationShaders::AnimationShaderRegistry> m_shaders;
    QQmlEngine m_engine;

    const QString m_slowPath = QStringLiteral("test.capture-slow");
    const QString m_fastPath = QStringLiteral("test.capture-fast");

    /// A shader-leg animator for @p role: a long show leg (slow) or a short
    /// one, and a short hide leg, with the fixture pack.
    std::unique_ptr<SurfaceAnimator> makeAnimator(const PhosphorLayer::Role& role, bool slowShow)
    {
        auto anim = std::make_unique<SurfaceAnimator>(m_registry, defaultsForTesting());
        anim->setAnimationShaderRegistry(m_shaders.get());
        SurfaceAnimator::Config config = defaultsForTesting();
        config.showShaderEffectId = QStringLiteral("capture-probe");
        config.showShaderProfile = slowShow ? m_slowPath : m_fastPath;
        config.hideShaderEffectId = QStringLiteral("capture-probe");
        config.hideShaderProfile = m_fastPath;
        anim->registerConfigForRole(role, config);
        return anim;
    }

    /// An anchor from QML, as every consumer declares it, under @p target.
    QQuickItem* makeQmlItem(QQuickItem* target, const QByteArray& qml)
    {
        QQmlComponent component(&m_engine);
        component.setData(qml, QUrl());
        if (!component.isReady()) {
            qWarning() << component.errors();
            return nullptr;
        }
        auto* item = qobject_cast<QQuickItem*>(component.create());
        if (!item) {
            return nullptr;
        }
        item->setParent(target);
        item->setParentItem(target);
        return item;
    }

private Q_SLOTS:
    void initTestCase()
    {
        m_registry.registerProfile(QStringLiteral("test.show"), makeProfile(20));
        m_registry.registerProfile(QStringLiteral("test.hide"), makeProfile(20));
        m_registry.registerProfile(m_slowPath, makeProfile(5000));
        m_registry.registerProfile(m_fastPath, makeProfile(20));

        QVERIFY(m_packRoot.isValid());
        const QString packDir = m_packRoot.path() + QStringLiteral("/capture-probe");
        QVERIFY(QDir(m_packRoot.path()).mkpath(QStringLiteral("capture-probe")));
        {
            QFile meta(packDir + QStringLiteral("/metadata.json"));
            QVERIFY(meta.open(QIODevice::WriteOnly));
            meta.write(R"({"id":"capture-probe","name":"Capture","description":"probe",)"
                       R"("author":"test","version":"1.0","category":"Test",)"
                       R"("fragmentShader":"effect.frag","parameters":[],"appliesTo":["appearance"]})");
        }
        {
            QFile frag(packDir + QStringLiteral("/effect.frag"));
            QVERIFY(frag.open(QIODevice::WriteOnly));
            frag.write("void main(){}\n");
        }
        m_shaders = std::make_unique<PhosphorAnimationShaders::AnimationShaderRegistry>();
        m_shaders->addSearchPath(m_packRoot.path());
        m_shaders->refresh();
        QVERIFY2(m_shaders->effect(QStringLiteral("capture-probe")).isValid(), "fixture pack must resolve");
    }

    void cleanupTestCase()
    {
        m_registry.unregisterProfile(QStringLiteral("test.show"));
        m_registry.unregisterProfile(QStringLiteral("test.hide"));
        m_registry.unregisterProfile(m_slowPath);
        m_registry.unregisterProfile(m_fastPath);
    }

    /// While a show leg runs, the capture renders the anchor live into its
    /// own texture, hides the anchor from the scene, sits off-screen at the
    /// anchor's size, and is the shader item's source. A consumer's own
    /// ShaderEffectSource beside the anchor stays visible, and a decorator
    /// is hidden.
    void captureFeedsTheShaderWhileALegRuns()
    {
        const PhosphorLayer::Role role =
            PhosphorShellPatterns::Modal().withScopePrefix(QStringLiteral("test-capture-live"));
        auto anim = makeAnimator(role, true);

        PhosphorLayer::Testing::MockTransport t;
        PhosphorLayer::Testing::MockScreenProvider s;
        SurfaceFactory f(PhosphorLayer::Testing::makeDeps(&t, &s));
        PhosphorLayer::SurfaceConfig cfg;
        cfg.role = PhosphorShellPatterns::Modal();
        cfg.contentItem = std::make_unique<QQuickItem>();
        cfg.screen = s.primary();
        cfg.keepMappedOnHide = true;
        cfg.debugName = QStringLiteral("capture-live");
        std::unique_ptr<Surface> surface(f.create(std::move(cfg)));
        QVERIFY(surface);
        surface->warmUp();
        QQuickItem* target = animatedItem(surface.get());
        QVERIFY(target);

        QQuickItem* anchor = makeQmlItem(target,
                                         "import QtQuick\n"
                                         "Item { property bool shaderAnchor: true; x: 10; y: 20;"
                                         " width: 100; height: 50 }");
        QVERIFY(anchor);
        QQuickItem* decorator = makeQmlItem(target, "import QtQuick\nItem { width: 100; height: 50 }");
        QVERIFY(decorator);
        QQuickItem* consumerCapture =
            makeQmlItem(target, "import QtQuick\nShaderEffectSource { x: -1000000; width: 10; height: 10 }");
        QVERIFY(consumerCapture);

        anim->beginShow(surface.get(), target, role, []() { });

        QQuickItem* capture = captureOf(anchor);
        QVERIFY2(capture, "the show leg must capture the anchor");
        QVERIFY(capture != consumerCapture);
        QCOMPARE(capture->parentItem(), target);
        QCOMPARE(capture->parent(), target);
        QCOMPARE(capture->property("live").toBool(), true);
        QCOMPARE(capture->property("hideSource").toBool(), true);
        QCOMPARE(capture->x(), kOffscreenCoord);
        QCOMPARE(capture->y(), kOffscreenCoord);
        QCOMPARE(capture->width(), qreal(100));
        QCOMPARE(capture->height(), qreal(50));

        auto* shaderItem = shaderItemBeside(anchor);
        QVERIFY(shaderItem);
        QCOMPARE(shaderItem->sourceItem(), capture);
        QCOMPARE(shaderItem->x(), qreal(10));
        QCOMPARE(shaderItem->y(), qreal(20));
        QCOMPARE(shaderItem->width(), qreal(100));

        QVERIFY2(!decorator->isVisible(), "the leg hides a decorator sibling");
        QVERIFY2(consumerCapture->isVisible(), "the leg never hides a ShaderEffectSource sibling");

        // Geometry sync: the capture and the shader item follow the anchor.
        anchor->setWidth(120);
        anchor->setHeight(60);
        anchor->setX(15);
        QCOMPARE(capture->width(), qreal(120));
        QCOMPARE(capture->height(), qreal(60));
        QCOMPARE(shaderItem->width(), qreal(120));
        QCOMPARE(shaderItem->height(), qreal(60));
        QCOMPARE(shaderItem->x(), qreal(15));

        anim->cancel(surface.get());
    }

    /// The shader item's iMouse follows the cursor in item-local pixels while
    /// the cursor is over the item, and is (-1, -1) after it leaves.
    void hoverDrivesIMouse()
    {
        const PhosphorLayer::Role role =
            PhosphorShellPatterns::Modal().withScopePrefix(QStringLiteral("test-capture-hover"));
        auto anim = makeAnimator(role, true);

        PhosphorLayer::Testing::MockTransport t;
        PhosphorLayer::Testing::MockScreenProvider s;
        SurfaceFactory f(PhosphorLayer::Testing::makeDeps(&t, &s));
        PhosphorLayer::SurfaceConfig cfg;
        cfg.role = PhosphorShellPatterns::Modal();
        cfg.contentItem = std::make_unique<QQuickItem>();
        cfg.screen = s.primary();
        cfg.keepMappedOnHide = true;
        cfg.debugName = QStringLiteral("capture-hover");
        std::unique_ptr<Surface> surface(f.create(std::move(cfg)));
        QVERIFY(surface);
        surface->warmUp();
        QQuickItem* target = animatedItem(surface.get());
        QVERIFY(target);
        QQuickWindow* window = surface->window();
        QVERIFY(window);
        window->resize(400, 300);
        target->setSize(QSizeF(400, 300));

        QQuickItem* anchor = makeQmlItem(target,
                                         "import QtQuick\n"
                                         "Item { property bool shaderAnchor: true; x: 50; y: 40;"
                                         " width: 100; height: 80 }");
        QVERIFY(anchor);

        anim->beginShow(surface.get(), target, role, []() { });
        auto* shaderItem = shaderItemBeside(anchor);
        QVERIFY(shaderItem);
        QObject* hover = hoverHandlerOf(shaderItem);
        QVERIFY2(hover, "the shader item must carry a HoverHandler");
        QCOMPARE(hover->property("parent").value<QQuickItem*>(), shaderItem);
        QCOMPARE(shaderItem->iMouse(), QPointF(-1.0, -1.0));

        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));

        const QPointF inside = shaderItem->mapToScene(QPointF(30, 25));
        sendMouseMove(window, inside);
        QTRY_COMPARE(shaderItem->iMouse(), QPointF(30, 25));

        const QPointF stillInside = shaderItem->mapToScene(QPointF(70, 60));
        sendMouseMove(window, stillInside);
        QTRY_COMPARE(shaderItem->iMouse(), QPointF(70, 60));

        sendMouseMove(window, QPointF(390, 290));
        QTRY_COMPARE(shaderItem->iMouse(), QPointF(-1.0, -1.0));

        anim->cancel(surface.get());
        window->hide();
    }

    /// The end of a leg parks the capture: no live render, the anchor back in
    /// the scene. The next leg on the same target wakes the same capture.
    void legEndParksAndTheNextLegWakesTheCapture()
    {
        const PhosphorLayer::Role role =
            PhosphorShellPatterns::Modal().withScopePrefix(QStringLiteral("test-capture-park"));
        auto anim = makeAnimator(role, false);

        PhosphorLayer::Testing::MockTransport t;
        PhosphorLayer::Testing::MockScreenProvider s;
        SurfaceFactory f(PhosphorLayer::Testing::makeDeps(&t, &s));
        PhosphorLayer::SurfaceConfig cfg;
        cfg.role = PhosphorShellPatterns::Modal();
        cfg.contentItem = std::make_unique<QQuickItem>();
        cfg.screen = s.primary();
        cfg.keepMappedOnHide = true;
        cfg.debugName = QStringLiteral("capture-park");
        std::unique_ptr<Surface> surface(f.create(std::move(cfg)));
        QVERIFY(surface);
        surface->warmUp();
        QQuickItem* target = animatedItem(surface.get());
        QVERIFY(target);

        QQuickItem* anchor = makeQmlItem(target,
                                         "import QtQuick\n"
                                         "Item { property bool shaderAnchor: true;"
                                         " width: 100; height: 50 }");
        QVERIFY(anchor);

        int shows = 0;
        anim->beginShow(surface.get(), target, role, [&shows]() {
            ++shows;
        });
        QPointer<QQuickItem> capture = captureOf(anchor);
        QVERIFY(capture);
        QTRY_COMPARE_WITH_TIMEOUT(shows, 1, 2000);

        QVERIFY(capture);
        QCOMPARE(capture->property("live").toBool(), false);
        QCOMPARE(capture->property("hideSource").toBool(), false);
        auto* shaderItem = shaderItemBeside(anchor);
        QVERIFY(shaderItem);
        QVERIFY2(!shaderItem->isVisible(), "a parked shader item draws nothing");

        int hides = 0;
        anim->beginHide(surface.get(), target, role, [&hides]() {
            ++hides;
        });
        QVERIFY2(capture, "the hide leg reuses the parked capture");
        QCOMPARE(captureSiblings(anchor).size(), 1);
        QCOMPARE(capture->property("sourceItem").value<QQuickItem*>(), anchor);
        QCOMPARE(capture->property("live").toBool(), true);
        QCOMPARE(capture->property("hideSource").toBool(), true);
        QCOMPARE(shaderItemBeside(anchor), shaderItem);
        QCOMPARE(shaderItem->sourceItem(), capture.data());
        QVERIFY(shaderItem->isVisible());
        QTRY_COMPARE_WITH_TIMEOUT(hides, 1, 2000);
        QCOMPARE(capture->property("live").toBool(), false);
        QCOMPARE(capture->property("hideSource").toBool(), false);
    }
};

QTEST_MAIN(TestSurfaceAnimatorCapture)
#include "test_surface_animator_capture.moc"
