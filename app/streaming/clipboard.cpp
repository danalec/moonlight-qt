#include "clipboard.h"

#include "backend/nvcomputer.h"
#include "backend/nvhttp.h"
#include "settings/streamingpreferences.h"

#include "SDL_compat.h"

#include <QMetaObject>
#include <QMutexLocker>

#include <utility>

ClipboardWorker::ClipboardWorker(ClipboardSync *owner, QObject *parent) :
    QObject(parent),
    m_Owner(owner)
{
}

void
ClipboardWorker::pushToHost(const QString &text, const ClipboardHostInfo &host)
{
    NvHTTP http(host.address, host.httpsPort, host.serverCert, host.useTrueUid);

    if (http.setClipboardText(text)) {
        m_Owner->enqueueResult({ClipboardResult::PushSucceeded, text});
    }
    else {
        m_Owner->enqueueResult({ClipboardResult::PushFailed, QString()});
    }
}

void
ClipboardWorker::pullFromHost(const ClipboardHostInfo &host)
{
    NvHTTP http(host.address, host.httpsPort, host.serverCert, host.useTrueUid);

    QString text;
    if (http.getClipboardText(text)) {
        m_Owner->enqueueResult({ClipboardResult::PullSucceeded, text});
    }
    else {
        m_Owner->enqueueResult({ClipboardResult::PullFailed, QString()});
    }
}

ClipboardSync::ClipboardSync(NvComputer *computer,
                             StreamingPreferences *preferences,
                             int sdlEventCode,
                             QObject *parent) :
    QObject(parent),
    m_Computer(computer),
    m_Preferences(preferences),
    m_SdlEventCode(sdlEventCode),
    m_WorkerThread(new QThread(this)),
    m_Worker(new ClipboardWorker(this)),
    m_Stopped(false),
    m_PushInFlight(false),
    m_PushPending(false),
    m_PendingPushForce(false),
    m_PullInFlight(false),
    m_ActivePullForce(false)
{
    // The host details are passed to the worker with a queued call
    qRegisterMetaType<ClipboardHostInfo>("ClipboardHostInfo");

    m_Worker->moveToThread(m_WorkerThread);

    connect(m_WorkerThread, &QThread::finished, m_Worker, &QObject::deleteLater);

    m_WorkerThread->start();
}

ClipboardSync::~ClipboardSync()
{
    stop();
    waitForShutdown();
}

void
ClipboardSync::stop()
{
    {
        QMutexLocker locker(&m_ResultMutex);
        if (m_Stopped) {
            return;
        }
        m_Stopped = true;
        m_PendingResults.clear();
    }

    m_WorkerThread->quit();
}

void
ClipboardSync::waitForShutdown()
{
    // Wait so no request can outlive the Session/ClipboardSync object
    m_WorkerThread->wait();
}

void
ClipboardSync::enqueueResult(ClipboardResult result)
{
    {
        QMutexLocker locker(&m_ResultMutex);
        if (m_Stopped) {
            return;
        }
        m_PendingResults.enqueue(std::move(result));
    }

    SDL_Event event = {};
    event.type = SDL_USEREVENT;
    event.user.code = m_SdlEventCode;
    SDL_PushEvent(&event);
}

void
ClipboardSync::processPendingResults()
{
    QQueue<ClipboardResult> results;
    {
        QMutexLocker locker(&m_ResultMutex);
        if (m_Stopped) {
            return;
        }
        results.swap(m_PendingResults);
    }

    while (!results.isEmpty()) {
        ClipboardResult result = results.dequeue();
        switch (result.type) {
        case ClipboardResult::PushSucceeded:
            handlePushSucceeded(result.text);
            break;
        case ClipboardResult::PushFailed:
            handlePushFailed();
            break;
        case ClipboardResult::PullSucceeded:
            m_PullInFlight = false;
            applyHostClipboard(result.text);
            break;
        case ClipboardResult::PullFailed:
            m_PullInFlight = false;
            m_ActivePullForce = false;
            break;
        }
    }
}

bool
ClipboardSync::canPushToHost() const
{
    if (m_Preferences->clipboardSyncMode == StreamingPreferences::CSM_OFF) {
        return false;
    }

    // NVIDIA GeForce Experience does not implement the clipboard endpoints
    if (m_Computer->isNvidiaServerSoftware) {
        return false;
    }

    return m_Preferences->clipboardSyncMode == StreamingPreferences::CSM_SEND ||
           m_Preferences->clipboardSyncMode == StreamingPreferences::CSM_BOTH;
}

bool
ClipboardSync::canPullFromHost() const
{
    if (m_Preferences->clipboardSyncMode == StreamingPreferences::CSM_OFF) {
        return false;
    }

    if (m_Computer->isNvidiaServerSoftware) {
        return false;
    }

    return m_Preferences->clipboardSyncMode == StreamingPreferences::CSM_RECEIVE ||
           m_Preferences->clipboardSyncMode == StreamingPreferences::CSM_BOTH;
}

ClipboardHostInfo
ClipboardSync::currentHostInfo() const
{
    ClipboardHostInfo info;
    info.address = m_Computer->activeAddress;
    info.httpsPort = m_Computer->activeHttpsPort;
    info.serverCert = m_Computer->serverCert;
    info.useTrueUid = !m_Computer->isNvidiaServerSoftware;
    return info;
}

void
ClipboardSync::pushToHost(bool force)
{
    if (!canPushToHost()) {
        return;
    }

    if (m_PushInFlight) {
        // Coalesce newer clipboard changes while a request is already in flight
        m_PushPending = true;
        m_PendingPushForce = m_PendingPushForce || force;
        return;
    }

    if (!SDL_HasClipboardText()) {
        return;
    }

    char *text = SDL_GetClipboardText();
    if (text == nullptr) {
        return;
    }

    QString localText = QString::fromUtf8(text);
    SDL_free(text);

    if (localText.isEmpty()) {
        return;
    }

    // Skip if the host already has this exact text unless forced manually
    if (!force && localText == m_LastSyncedText) {
        return;
    }

    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                "Sending local clipboard to the host (%d characters)",
                static_cast<int>(localText.length()));

    m_PushInFlight = true;

    QMetaObject::invokeMethod(m_Worker, "pushToHost", Qt::QueuedConnection,
                              Q_ARG(QString, localText),
                              Q_ARG(ClipboardHostInfo, currentHostInfo()));
}

void
ClipboardSync::pullFromHost(bool force)
{
    if (!canPullFromHost()) {
        return;
    }

    if (m_PullInFlight) {
        if (force) {
            m_ActivePullForce = true;
        }
        return;
    }

    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "Requesting the host clipboard");

    m_PullInFlight = true;
    m_ActivePullForce = force;

    QMetaObject::invokeMethod(m_Worker, "pullFromHost", Qt::QueuedConnection,
                              Q_ARG(ClipboardHostInfo, currentHostInfo()));
}

void
ClipboardSync::applyHostClipboard(const QString &text)
{
    bool forced = m_ActivePullForce;
    m_ActivePullForce = false;

    if (text.isEmpty()) {
        // Never clear the local clipboard because the host had nothing to share
        return;
    }

    if (!forced && text == m_LastSyncedText) {
        return;
    }

    if (SDL_HasClipboardText()) {
        char *current = SDL_GetClipboardText();
        if (current != nullptr) {
            QString currentText = QString::fromUtf8(current);
            SDL_free(current);

            if (currentText == text) {
                m_LastSyncedText = text;
                return;
            }
        }
    }

    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                "Applying the host clipboard to the local clipboard (%d characters)",
                static_cast<int>(text.length()));

    // Record before SDL_SetClipboardText so any synchronous SDL_CLIPBOARDUPDATE
    // does not bounce the host's own text back to it.
    QString previousSyncedText = m_LastSyncedText;
    m_LastSyncedText = text;

    if (SDL_SetClipboardText(text.toUtf8().constData()) != 0) {
        m_LastSyncedText = previousSyncedText;
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Failed to set the local clipboard");
        return;
    }

    emit hostClipboardApplied(text);
}

void
ClipboardSync::handlePushSucceeded(const QString &text)
{
    m_PushInFlight = false;
    m_LastSyncedText = text;

    if (m_PushPending) {
        bool pendingForce = m_PendingPushForce;
        m_PushPending = false;
        m_PendingPushForce = false;
        pushToHost(pendingForce);
    }
}

void
ClipboardSync::handlePushFailed()
{
    m_PushInFlight = false;
    m_PushPending = false;
    m_PendingPushForce = false;
}
