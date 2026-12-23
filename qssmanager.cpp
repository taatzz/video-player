#include "qssmanager.h"

#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTimer>
#include <QWidget>

QssManager::QssManager(QObject* parent)
    : QObject(parent)
{
    // 编辑器保存文件可能触发多次 fileChanged/directoryChanged，做一次简单防抖
    m_reloadTimer = new QTimer(this);
    m_reloadTimer->setSingleShot(true);
    m_reloadTimer->setInterval(80);
    connect(m_reloadTimer, &QTimer::timeout, this, &QssManager::reload);

    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, &QssManager::onWatchedPathChanged);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, &QssManager::onWatchedPathChanged);
}

QssManager::~QssManager()
{
    if (!m_watcher.files().isEmpty())
        m_watcher.removePaths(m_watcher.files());
    if (!m_watcher.directories().isEmpty())
        m_watcher.removePaths(m_watcher.directories());
}

bool QssManager::watchFile(const QString& filePath)
{
    const QString absolute = QFileInfo(filePath).absoluteFilePath();

    if (!m_watcher.files().isEmpty())
        m_watcher.removePaths(m_watcher.files());
    if (!m_watcher.directories().isEmpty())
        m_watcher.removePaths(m_watcher.directories());

    m_filePath = absolute;
    ensureWatched();
    reload();

    return QFileInfo::exists(absolute);
}

void QssManager::addTarget(QWidget* widget)
{
    if (!widget)
        return;
    if (!m_targets.contains(widget))
        m_targets.append(QPointer<QWidget>(widget));

    if (!m_styleSheet.isEmpty())
        widget->setStyleSheet(m_styleSheet);
}

void QssManager::onWatchedPathChanged(const QString& path)
{
    Q_UNUSED(path)
    if (m_reloadTimer)
        m_reloadTimer->start();
}

void QssManager::ensureWatched()
{
    if (m_filePath.isEmpty())
        return;

    // 有些编辑器保存时是"删旧文件再写新文件"或原子重命名，
    // 这会导致 QFileSystemWatcher 丢掉对文件的监听，所以每次都要重新补上
    if (QFileInfo::exists(m_filePath) && !m_watcher.files().contains(m_filePath))
        m_watcher.addPath(m_filePath);

    const QString dir = QFileInfo(m_filePath).absolutePath();
    if (QDir(dir).exists() && !m_watcher.directories().contains(dir))
        m_watcher.addPath(dir);
}

void QssManager::reload()
{
    if (m_filePath.isEmpty())
        return;

    QFile file(m_filePath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        qWarning() << "[QSS] 无法读取样式文件:" << m_filePath << file.errorString();
        ensureWatched();
        return;
    }

    const QString css = QString::fromUtf8(file.readAll());
    file.close();
    ensureWatched();

    if (css == m_styleSheet)
        return;

    m_styleSheet = css;
    applyStyleSheet();
    qInfo() << "[QSS] 已加载样式:" << m_filePath;
    emit stylesheetReloaded(m_filePath);
}

void QssManager::applyStyleSheet()
{
    for (const QPointer<QWidget>& target : m_targets) {
        if (target)
            target->setStyleSheet(m_styleSheet);
    }
}

QString QssManager::resolveStyleFile(const QString& fileName)
{
    QStringList candidates;

    const QString envDir = qEnvironmentVariable("PLAYER_QSS_DIR");
    if (!envDir.isEmpty())
        candidates << QDir(envDir).filePath(fileName);

#if defined(PLAYER_SOURCE_DIR)
    // 开发时优先监听源码目录里的样式文件，编辑保存即可热更新
    candidates << QDir(QStringLiteral(PLAYER_SOURCE_DIR) + QStringLiteral("/styles")).filePath(fileName);
#endif

    candidates << QDir(QCoreApplication::applicationDirPath() + QStringLiteral("/styles")).filePath(fileName);

    for (const QString& path : candidates) {
        if (QFileInfo::exists(path))
            return path;
    }
    return candidates.isEmpty() ? QString() : candidates.first();
}
