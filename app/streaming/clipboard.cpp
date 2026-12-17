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
    m_RequestInFlight(false),
    m_PendingRequest(PendingRequest::None),
    m_PendingForce(false),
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
            m_RequestInFlight = false;
            applyHostClipboard(result.text);
            dispatchPendingRequest();
            break;
        case ClipboardResult::PullFailed:
            m_RequestInFlight = false;
            m_ActivePullForce = false;
            if (m_PendingRequest == PendingRequest::Pull && !m_PendingForce) {
                m_PendingRequest = PendingRequest::None;
                m_PendingForce = false;
            }
            else {
                dispatchPendingRequest();
            }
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

QString
ClipboardSync::normalizeLineEndings(QString text)
{
    text.replace("\r\n", "\n");
    text.replace('\r', '\n');
    return text;
}

void
ClipboardSync::pushToHost(bool force)
{
    if (!canPushToHost()) {
        return;
    }

    if (m_RequestInFlight) {
        // Coalesce newer clipboard changes while a request is already in flight
        if (m_PendingRequest == PendingRequest::Push) {
            m_PendingForce = m_PendingForce || force;
        }
        else {
            m_PendingRequest = PendingRequest::Push;
            m_PendingForce = force;
        }
        return;
    }

    startPushToHost(force);
}

void
ClipboardSync::startPushToHost(bool force)
{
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

    QString normalizedText = normalizeLineEndings(localText);

    // Skip if the host already has this exact text unless forced manually
    if (!force && normalizedText == m_LastSyncedText) {
        return;
    }

    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                "Sending local clipboard to the host (%d characters)",
                static_cast<int>(normalizedText.length()));

    m_RequestInFlight = true;

    QMetaObject::invokeMethod(m_Worker, "pushToHost", Qt::QueuedConnection,
                              Q_ARG(QString, normalizedText),
                              Q_ARG(ClipboardHostInfo, currentHostInfo()));
}

void
ClipboardSync::pullFromHost(bool force)
{
    if (!canPullFromHost()) {
        return;
    }

    if (m_RequestInFlight) {
        if (m_PendingRequest == PendingRequest::Pull) {
            m_PendingForce = m_PendingForce || force;
        }
        else {
            m_PendingRequest = PendingRequest::Pull;
            m_PendingForce = force;
        }
        return;
    }

    startPullFromHost(force);
}

void
ClipboardSync::startPullFromHost(bool force)
{
    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "Requesting the host clipboard");

    m_RequestInFlight = true;
    m_ActivePullForce = force;

    QMetaObject::invokeMethod(m_Worker, "pullFromHost", Qt::QueuedConnection,
                              Q_ARG(ClipboardHostInfo, currentHostInfo()));
}

void
ClipboardSync::dispatchPendingRequest()
{
    if (m_RequestInFlight || m_PendingRequest == PendingRequest::None) {
        return;
    }

    PendingRequest nextRequest = m_PendingRequest;
    bool force = m_PendingForce;
    m_PendingRequest = PendingRequest::None;
    m_PendingForce = false;

    if (nextRequest == PendingRequest::Push && canPushToHost()) {
        startPushToHost(force);
    }
    else if (nextRequest == PendingRequest::Pull && canPullFromHost()) {
        startPullFromHost(force);
    }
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

    QString normalizedText = normalizeLineEndings(text);

    if (!forced && normalizedText == m_LastSyncedText) {
        return;
    }

    if (SDL_HasClipboardText()) {
        char *current = SDL_GetClipboardText();
        if (current != nullptr) {
            QString currentText = normalizeLineEndings(QString::fromUtf8(current));
            SDL_free(current);

            if (currentText == normalizedText) {
                m_LastSyncedText = normalizedText;
                return;
            }
        }
    }

    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                "Applying the host clipboard to the local clipboard (%d characters)",
                static_cast<int>(normalizedText.length()));

    // Record before SDL_SetClipboardText so any synchronous SDL_CLIPBOARDUPDATE
    // does not bounce the host's own text back to it.
    QString previousSyncedText = m_LastSyncedText;
    m_LastSyncedText = normalizedText;

    if (SDL_SetClipboardText(normalizedText.toUtf8().constData()) != 0) {
        m_LastSyncedText = previousSyncedText;
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Failed to set the local clipboard");
        return;
    }

    emit hostClipboardApplied(normalizedText);
}

void
ClipboardSync::handlePushSucceeded(const QString &text)
{
    m_RequestInFlight = false;
    m_LastSyncedText = normalizeLineEndings(text);

    dispatchPendingRequest();
}

void
ClipboardSync::handlePushFailed()
{
    m_RequestInFlight = false;

    if (m_PendingRequest == PendingRequest::Push && !m_PendingForce) {
        m_PendingRequest = PendingRequest::None;
        m_PendingForce = false;
    }
    else {
        dispatchPendingRequest();
    }
}
