// SPDX-FileCopyrightText: 2018 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "BrowserExtension.hpp"

#include "singletons/NativeMessaging.hpp"
#include "singletons/Paths.hpp"
#include "util/RenameThread.hpp"

#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>

#include <iostream>
#include <thread>

#ifdef Q_OS_WIN
#    include <fcntl.h>
#    include <io.h>

#    include <cstdio>

#endif

namespace {

using namespace chatterino;

void initFileMode()
{
#ifdef Q_OS_WIN
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
}

// TODO(Qt6): Use QUtf8String
void sendToBrowser(QLatin1String str)
{
    auto len = static_cast<uint32_t>(str.size());
    std::cout.write(reinterpret_cast<const char *>(&len), sizeof(len));
    std::cout.write(str.data(), str.size());
    std::cout.flush();
}

QByteArray receiveFromBrowser()
{
    uint32_t size = 0;
    std::cin.read(reinterpret_cast<char *>(&size), sizeof(size));

    if (std::cin.eof())
    {
        return {};
    }

    QByteArray buffer{static_cast<QByteArray::size_type>(size),
                      Qt::Uninitialized};
    std::cin.read(buffer.data(), size);

    return buffer;
}

void runLoop(const Paths &paths)
{
    QEventLoop loop;
    const auto sessionPath = nm::detail::browserSessionPath(paths);
    QFileSystemWatcher watcher;
    QByteArray lastSession;
    auto requestSelection = [&] {
        QFile file(sessionPath);
        if (!file.open(QIODevice::ReadOnly))
        {
            return;
        }
        const auto session = file.readAll();
        if (!session.isEmpty() && session != lastSession)
        {
            lastSession = session;
            sendToBrowser(
                QLatin1String{R"({"type":"status","status":"app-ready"})"});
        }
    };
    // Watch the directory because QSaveFile replaces the session file atomically.
    QObject::connect(&watcher, &QFileSystemWatcher::directoryChanged, &loop,
                     requestSelection);
    watcher.addPath(QFileInfo(sessionPath).absolutePath());
    requestSelection();

    // Keep the host alive while the browser's native port is connected.
    // All browser output stays on this event-loop thread.
    auto inputThread = std::thread([&loop] {
        while (true)
        {
            auto buffer = receiveFromBrowser();
            if (buffer.isNull())
            {
                QMetaObject::invokeMethod(&loop, &QEventLoop::quit,
                                          Qt::QueuedConnection);
                return;
            }
            QMetaObject::invokeMethod(
                &loop,
                [buffer = std::move(buffer)] {
                    nm::client::sendMessage(buffer);
                },
                Qt::QueuedConnection);
        }
    });
    renameThread(inputThread, "BrowserInput");
    loop.exec();
    inputThread.join();
    sendToBrowser(QLatin1String{
        R"({"type":"status","status":"exiting-host","reason":"received EOF"})"});
    _Exit(0);
}
}  // namespace

namespace chatterino {

void runBrowserExtensionHost(const Paths &paths)
{
    initFileMode();

    runLoop(paths);
}

}  // namespace chatterino
