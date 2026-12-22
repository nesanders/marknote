// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "mathrenderer.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QFile>
#include <QJSEngine>
#include <QLoggingCategory>

using namespace Qt::StringLiterals;

Q_LOGGING_CATEGORY(MathLog, "marknote.math", QtWarningMsg)

/// Lives on the thread: MathJax takes a third of a second to load, and some 30 ms for a formula.
class MathWorker : public QObject
{
    Q_OBJECT

public:
    MathFormula draw(const QString &tex, bool display)
    {
        MathFormula formula;
        load();
        if (!m_render.isCallable() || tex.size() > 20000) {
            return formula;
        }
        const QJSValue result = m_render.call({tex, display});
        const QJSValue svg = result.property(u"svg"_s);
        if (!svg.isString()) { // (what MathJax throws is no Error)
            qCDebug(MathLog) << "Not valid:" << result.toString();
            return formula;
        }
        formula.svg = svg.toString().toUtf8();
        formula.width = result.property(u"width"_s).toNumber();
        formula.height = result.property(u"height"_s).toNumber();
        formula.depth = result.property(u"depth"_s).toNumber();
        return formula;
    }

private:
    void load()
    {
        if (m_engine) {
            return;
        }
        Q_INIT_RESOURCE(math);
        m_engine = new QJSEngine(this);
        m_engine->globalObject().setProperty(u"globalThis"_s, m_engine->globalObject());
        QFile file(u":/org/kde/marknote/math/mathjax_bundle.js"_s);
        if (!file.open(QIODevice::ReadOnly)) {
            qCWarning(MathLog) << "No MathJax in the program";
            return;
        }
        const QJSValue loaded = m_engine->evaluate(QString::fromUtf8(file.readAll()), u"mathjax_bundle.js"_s);
        if (loaded.isError()) {
            qCWarning(MathLog) << "MathJax does not load:" << loaded.toString();
            return;
        }
        m_render = m_engine->globalObject().property(u"renderMath"_s);
    }

    QJSEngine *m_engine = nullptr;
    QJSValue m_render;
};

MathRenderer *MathRenderer::instance()
{
    static auto *self = new MathRenderer(QCoreApplication::instance());
    return self;
}

MathRenderer::MathRenderer(QObject *parent)
    : QObject(parent)
    , m_formulas(16 * 1024 * 1024)
    , m_worker(new MathWorker)
{
    m_worker->moveToThread(&m_thread);
    connect(&m_thread, &QThread::finished, m_worker, &QObject::deleteLater);
    m_thread.setObjectName(u"math"_s);
    m_tell.setSingleShot(true);
    m_tell.setInterval(30);
    connect(&m_tell, &QTimer::timeout, this, &MathRenderer::ready);
}

MathRenderer::~MathRenderer()
{
    m_thread.quit();
    m_thread.wait();
}

QString MathRenderer::keyOf(const QString &tex, bool display)
{
    const QByteArray text = QByteArray(display ? "D" : "I") + tex.toUtf8();
    return QString::fromLatin1(QCryptographicHash::hash(text, QCryptographicHash::Sha1).toHex());
}

std::optional<MathFormula> MathRenderer::drawn(const QString &key) const
{
    QMutexLocker lock(&m_mutex);
    const MathFormula *formula = m_formulas.object(key);
    return formula ? std::optional(*formula) : std::nullopt;
}

std::optional<MathFormula> MathRenderer::formula(const QString &tex, bool display)
{
    const QString key = keyOf(tex, display);
    if (const auto known = drawn(key)) {
        return known;
    }
    {
        QMutexLocker lock(&m_mutex);
        if (m_asked.contains(key)) {
            return std::nullopt;
        }
        m_asked.insert(key);
        if (!m_thread.isRunning()) {
            m_thread.start(QThread::LowPriority);
        }
    }
    QMetaObject::invokeMethod(m_worker, [this, key, tex, display]() {
        auto *formula = new MathFormula(m_worker->draw(tex, display));
        {
            QMutexLocker lock(&m_mutex);
            m_asked.remove(key);
            m_formulas.insert(key, formula, formula->svg.size() + 100);
        }
        QMetaObject::invokeMethod(
            this,
            [this]() {
                if (!m_tell.isActive()) {
                    m_tell.start();
                }
            },
            Qt::QueuedConnection);
    });
    return std::nullopt;
}

#include "mathrenderer.moc"
#include "moc_mathrenderer.cpp"
