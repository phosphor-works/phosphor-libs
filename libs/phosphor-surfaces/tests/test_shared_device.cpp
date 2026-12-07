// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// SurfaceManagerConfig::shareGraphicsDevice: the windows of one manager render
// through one QRhi. The test runs with the basic render loop and the Null
// graphics API (main() below and the test environment in CMakeLists.txt), so
// it needs no GPU and still renders real frames.

#include <PhosphorSurfaces/SurfaceManager.h>

#include <PhosphorLayer/Surface.h>
#include <PhosphorLayer/SurfaceFactory.h>

#include "mocks/mockscreenprovider.h"
#include "mocks/mocktransport.h"
#include "mocks/testroles.h"

#include <QExposeEvent>
#include <QGuiApplication>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QSGRendererInterface>
#include <QTest>

#include <memory>

using PhosphorLayer::Surface;
using PhosphorLayer::SurfaceConfig;
using PhosphorLayer::SurfaceFactory;
using PhosphorLayer::Testing::MockScreenProvider;
using PhosphorLayer::Testing::MockTransport;
using PhosphorSurfaces::SurfaceManager;
using PhosphorSurfaces::SurfaceManagerConfig;

class TestSharedDevice : public QObject
{
    Q_OBJECT

private:
    static SurfaceConfig buildConfig(QScreen* screen, const QString& name)
    {
        SurfaceConfig cfg;
        cfg.role = PhosphorLayer::Testing::makeHudRole(name);
        cfg.contentItem = std::make_unique<QQuickItem>();
        cfg.screen = screen;
        cfg.debugName = name;
        return cfg;
    }

    // Show two surfaces of one manager and wait until both windows have
    // rendered, so each one has the QRhi it renders through.
    static std::pair<QQuickWindow*, QQuickWindow*> showTwo(SurfaceManager& manager, MockScreenProvider& screens)
    {
        Surface* a = manager.createSurface(buildConfig(screens.primary(), QStringLiteral("shared-a")));
        Surface* b = manager.createSurface(buildConfig(screens.primary(), QStringLiteral("shared-b")));
        if (!a || !b) {
            return {nullptr, nullptr};
        }
        a->show();
        b->show();
        return {a->window(), b->window()};
    }

private Q_SLOTS:
    void windowsShareOneQRhi()
    {
        MockTransport transport;
        MockScreenProvider screens;
        SurfaceFactory factory(PhosphorLayer::Testing::makeDeps(&transport, &screens));
        SurfaceManagerConfig config;
        config.surfaceFactory = &factory;
        config.shareGraphicsDevice = true;
        SurfaceManager manager(std::move(config));

        auto [first, second] = showTwo(manager, screens);
        QVERIFY(first);
        QVERIFY(second);
        QTRY_VERIFY(first->rhi() != nullptr);
        QTRY_VERIFY(second->rhi() != nullptr);
        QVERIFY(manager.sharedRhi() != nullptr);
        QCOMPARE(first->rhi(), manager.sharedRhi());
        QCOMPARE(second->rhi(), manager.sharedRhi());
    }

    void windowsGetTheirOwnQRhiByDefault()
    {
        // The premise of the option: without it, Qt Quick gives each window a
        // QRhi of its own, also with the basic render loop.
        MockTransport transport;
        MockScreenProvider screens;
        SurfaceFactory factory(PhosphorLayer::Testing::makeDeps(&transport, &screens));
        SurfaceManagerConfig config;
        config.surfaceFactory = &factory;
        SurfaceManager manager(std::move(config));

        auto [first, second] = showTwo(manager, screens);
        QVERIFY(first);
        QVERIFY(second);
        QTRY_VERIFY(first->rhi() != nullptr);
        QTRY_VERIFY(second->rhi() != nullptr);
        QCOMPARE(manager.sharedRhi(), nullptr);
        QVERIFY(first->rhi() != second->rhi());
    }

    void everyRenderedFrameOfASharedWindowIsPresented()
    {
        // An expose renders at once and uses up an update that Qt Quick asked
        // for just before. Without the guard, that update's UpdateRequest then
        // renders a frame that is not presented, which desynchronizes the
        // frame slots of a QRhi shared by several swapchains.
        MockTransport transport;
        MockScreenProvider screens;
        SurfaceFactory factory(PhosphorLayer::Testing::makeDeps(&transport, &screens));
        SurfaceManagerConfig config;
        config.surfaceFactory = &factory;
        config.shareGraphicsDevice = true;
        SurfaceManager manager(std::move(config));
        auto [window, other] = showTwo(manager, screens);
        QVERIFY(window);
        QVERIFY(other);
        QSignalSpy swapped(window, &QQuickWindow::frameSwapped);
        QTRY_VERIFY(swapped.count() > 0);
        QTest::qWait(50);

        QSignalSpy rendered(window, &QQuickWindow::afterRendering);
        swapped.clear();
        // An update is asked for, and an expose arrives before its UpdateRequest.
        window->update();
        QExposeEvent expose(QRegion(QRect(QPoint(), window->size())));
        QCoreApplication::sendEvent(window, &expose);
        QTest::qWait(200);

        QVERIFY(rendered.count() > 0);
        QCOMPARE(swapped.count(), rendered.count());
    }

    void sharingNeedsTheBasicRenderLoop()
    {
        // One QRhi must stay on one thread, so another render loop gets no
        // shared device. The environment variable is read when the manager
        // creates the device, so a change here is seen.
        const QByteArray saved = qgetenv("QSG_RENDER_LOOP");
        qputenv("QSG_RENDER_LOOP", "threaded");
        MockTransport transport;
        MockScreenProvider screens;
        SurfaceFactory factory(PhosphorLayer::Testing::makeDeps(&transport, &screens));
        SurfaceManagerConfig config;
        config.surfaceFactory = &factory;
        config.shareGraphicsDevice = true;
        SurfaceManager manager(std::move(config));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("shareGraphicsDevice needs")));
        Surface* surface = manager.createSurface(buildConfig(screens.primary(), QStringLiteral("unshared")));
        qputenv("QSG_RENDER_LOOP", saved);
        QVERIFY(surface);
        QCOMPARE(manager.sharedRhi(), nullptr);
    }
};

int main(int argc, char** argv)
{
    // The render loop and the graphics API are chosen once for the process,
    // before the first window.
    qputenv("QSG_RENDER_LOOP", "basic");
    // The offscreen platform reports no QRhi support, and Qt Quick then picks
    // its software renderer, which has no QRhi at all. Ask for the QRhi
    // renderer with the Null backend, which needs no GPU.
    qputenv("QT_QUICK_BACKEND", "rhi");
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Null);
    QGuiApplication app(argc, argv);
    TestSharedDevice test;
    return QTest::qExec(&test, argc, argv);
}

#include "test_shared_device.moc"
