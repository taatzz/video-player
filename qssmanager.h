#pragma once

#include <QFileSystemWatcher>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>

class QTimer;
class QWidget;

// 通用 QSS 样式管理器：
// - 读取样式文件并应用到注册的目标控件（只作用在目标子树，不覆盖 Fluent 的全局样式）；
// - 通过 QFileSystemWatcher 监听样式文件和所在目录，文件保存/替换后自动重新加载并应用。
class QssManager : public QObject
{
    Q_OBJECT

public:
    explicit QssManager(QObject* parent = nullptr);
    ~QssManager() override;

    // 开始监听并立即加载指定 QSS 文件；返回文件是否存在
    bool watchFile(const QString& filePath);

    // 把当前样式应用到指定控件（包括其所有子控件），后续热更新也会同步应用
    void addTarget(QWidget* widget);

    QString filePath() const { return m_filePath; }
    QString styleSheet() const { return m_styleSheet; }

    // 查找样式文件：环境变量 PLAYER_QSS_DIR > 源码 styles/ 目录（开发热更新）> 可执行文件 styles/ 目录
    static QString resolveStyleFile(const QString& fileName);

public slots:
    // 手动重新读取并应用样式
    void reload();

signals:
    void stylesheetReloaded(const QString& filePath);

private slots:
    void onWatchedPathChanged(const QString& path);

private:
    void applyStyleSheet();
    void ensureWatched();

    QFileSystemWatcher m_watcher;
    QTimer* m_reloadTimer = nullptr;
    QString m_filePath;
    QString m_styleSheet;
    QList<QPointer<QWidget>> m_targets;
};
