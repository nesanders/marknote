// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "hangrecorder.h"

#include <QClipboard>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJSEngine>
#include <QSemaphore>
#include <QThread>

#if defined(Q_OS_LINUX) && defined(__GLIBC__)
#define CAN_TAKE_STACKS 1
#include <csignal>
#include <cxxabi.h>
#include <dlfcn.h>
#include <execinfo.h>
#include <pthread.h>
#include <semaphore.h>
#endif

using namespace Qt::StringLiterals;

namespace
{
constexpr qint64 s_maxFile = 512 * 1024;
HangRecorder *s_instance = nullptr;

qint64 now()
{
    return QDateTime::currentMSecsSinceEpoch();
}

#ifdef CAN_TAKE_STACKS
constexpr int s_maxFrames = 80;
void *s_frames[s_maxFrames];
int s_count = 0;
sem_t s_taken;
pthread_t s_main;

void takeStack(int)
{
    const int saved = errno;
    s_count = backtrace(s_frames, s_maxFrames);
    sem_post(&s_taken);
    errno = saved;
}

QString describe(void *address)
{
    Dl_info info;
    if (!dladdr(address, &info) || !info.dli_fname) {
        return u"?"_s; // generated code
    }
    QString out = QFileInfo(QString::fromLocal8Bit(info.dli_fname)).fileName() + u"+0x"_s
        + QString::number(quintptr(address) - quintptr(info.dli_fbase), 16);
    if (info.dli_sname) {
        int status = 0;
        char *name = abi::__cxa_demangle(info.dli_sname, nullptr, nullptr, &status);
        out += u' ' + QString::fromUtf8(status == 0 ? name : info.dli_sname).left(120);
        free(name);
    }
    return out;
}

QStringList mainStack()
{
    while (sem_trywait(&s_taken) == 0) { }
    if (pthread_kill(s_main, SIGURG) != 0) {
        return {};
    }
    timespec until;
    clock_gettime(CLOCK_REALTIME, &until);
    until.tv_sec += 1;
    while (sem_timedwait(&s_taken, &until) != 0) {
        if (errno != EINTR) {
            return {};
        }
    }
    QStringList out;
    for (int i = 2; i < s_count; ++i) { // without the handler itself
        out << describe(s_frames[i]);
    }
    return out;
}
#endif
}

HangRecorder::HangRecorder(QObject *parent)
    : QObject(parent)
{
}

HangRecorder::~HangRecorder()
{
    stop();
}

HangRecorder *HangRecorder::instance()
{
    if (!s_instance) {
        s_instance = new HangRecorder(qApp);
    }
    return s_instance;
}

HangRecorder *HangRecorder::create(QQmlEngine *, QJSEngine *)
{
    QJSEngine::setObjectOwnership(instance(), QJSEngine::CppOwnership);
    return instance();
}

void HangRecorder::start(const QString &file, int thresholdMs)
{
    m_file = file;
    m_threshold = thresholdMs;
#ifdef CAN_TAKE_STACKS
    if (m_thread) {
        return;
    }
    QDir().mkpath(QFileInfo(file).path());
    if (QFileInfo(file).size() > s_maxFile) {
        QFile::remove(file + u".old"_s);
        QFile::rename(file, file + u".old"_s);
    }
    s_main = pthread_self();
    sem_init(&s_taken, 0, 0);
    backtrace(s_frames, 1); // loads what it needs now, not in the handler
    struct sigaction action = {};
    action.sa_handler = takeStack;
    action.sa_flags = SA_RESTART;
    sigemptyset(&action.sa_mask);
    sigaction(SIGURG, &action, nullptr); // ignored by default: no harm when it comes from elsewhere

    m_lastBeat = now();
    m_beat.setInterval(std::min(100, thresholdMs / 2));
    connect(&m_beat, &QTimer::timeout, this, [this]() {
        m_lastBeat = now();
    });
    m_beat.start();
    qApp->installEventFilter(this);
    m_stop = false;
    m_thread.reset(QThread::create([this]() {
        watch();
    }));
    m_thread->start(QThread::HighPriority);
#endif
}

void HangRecorder::stop()
{
    if (m_thread) {
        m_stop = true;
        m_thread->wait();
        m_thread.reset();
        m_beat.stop();
    }
}

bool HangRecorder::eventFilter(QObject *watched, QEvent *event)
{
    switch (event->type()) {
    case QEvent::KeyPress:
    case QEvent::MouseButtonPress:
    case QEvent::Wheel:
        m_lastInputType = event->type();
        m_lastInput = now();
        break;
    default:
        break;
    }
    return QObject::eventFilter(watched, event);
}

void HangRecorder::watch()
{
#ifdef CAN_TAKE_STACKS
    qint64 lastRound = now();
    while (!m_stop) {
        QThread::msleep(50);
        const qint64 round = now();
        // This thread was held up as well: the computer slept or is overloaded.
        const bool allHeld = round - lastRound > 1000;
        lastRound = round;
        const qint64 beat = m_lastBeat;
        if (allHeld || round - beat < m_threshold) {
            continue;
        }
        QString text;
        QStringList last;
        int samples = 0;
        qint64 next = round;
        while (!m_stop && m_lastBeat == beat) {
            if (now() >= next && samples < 12) {
                const QStringList stack = mainStack();
                // The frames up to where it differs from the sample before.
                int same = 0;
                while (same < stack.size() && same < last.size() && stack.at(stack.size() - 1 - same) == last.at(last.size() - 1 - same)) {
                    ++same;
                }
                text += u"  at %1 ms:\n"_s.arg(now() - beat);
                for (const QString &frame : stack.mid(0, stack.size() - same)) {
                    text += u"    "_s + frame + u'\n';
                }
                if (same > 0) {
                    text += u"    (+%1 frames as before)\n"_s.arg(same);
                }
                last = stack;
                ++samples;
                next = now() + (samples < 6 ? 150 : 1500);
            }
            QThread::msleep(20);
        }
        const qint64 end = now();
        lastRound = end;
        static const QHash<int, QString> inputs{{QEvent::KeyPress, u"key"_s}, {QEvent::MouseButtonPress, u"click"_s}, {QEvent::Wheel, u"scroll"_s}};
        const qint64 input = m_lastInput;
        write(u"HANG %1 ms at %2 (last input: %3)\n"_s.arg(QString::number(end - beat),
                                                         QDateTime::fromMSecsSinceEpoch(beat).toString(Qt::ISODateWithMs),
                                                         input ? u"%1, %2 ms before"_s.arg(inputs.value(m_lastInputType)).arg(beat - input) : u"none"_s)
              + text);
    }
#endif
}

void HangRecorder::write(const QString &text) const
{
    QFile file(m_file);
    if (file.size() < 2 * s_maxFile && file.open(QIODevice::Append)) {
        file.write(text.toUtf8());
    }
}

QString HangRecorder::report() const
{
    QFile file(m_file);
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
}

bool HangRecorder::copyReport() const
{
    const QString text = report();
    if (text.isEmpty()) {
        return false;
    }
    // The newest ones.
    QGuiApplication::clipboard()->setText(text.size() > 60000 ? text.mid(text.indexOf(u"\nHANG"_s, text.size() - 60000) + 1) : text);
    return true;
}
