#pragma once

#include <Fluent/FluentMenu.h>
#include <Fluent/FluentWidget.h>
#include <QMainWindow>
#include <Fluent/FluentMainWindow.h>

#include <memory>
#include <qglobal.h>
#include <thread>
#include <QPointer>

#include "control.h"

class Player;
class VideoWidget;
class SDLRenderer;
class QTimer;
class QssManager;

namespace Fluent {
class FluentFlyout;
class FluentLabel;
}

QT_BEGIN_NAMESPACE
namespace Ui {
    class MainWindow;
}
QT_END_NAMESPACE

class MainWindow : public Fluent::FluentMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow();

signals:
    // void openDir(QStringList files);

private:
    void initSingalSlot(); // 信号槽
    void initShortcuts(); // 快捷键
    void togglePlayback(); // 暂停/播放
    void seekRelative(double seconds); // seek
    void adjustVolume(int volume); // 调整音量
    void toggleFullScreen(); 
    void showFileOpenInfo(QString&& title, QString&& info);
    void startPlayback(const QString& file_path);
    void stopPlayback();
    void setVideoSurfaceVisible(bool visible);
    void processFolder(const QString& folder_path);

    Ui::MainWindow *ui;
    Fluent::FluentMenu* m_file_menu = nullptr;
    QString m_file_path;
    QStringList m_files_list;
    Fluent::FluentWidget* m_player_widget = nullptr;
    Control* m_control = nullptr;
    VideoWidget* m_video_widget = nullptr;
    QWidget* m_idle_widget = nullptr;

    // 播放器：run() 内部是阻塞事件循环，必须放在工作线程，避免卡住 Qt 界面
    std::unique_ptr<Player> m_player;
    std::thread m_player_thread;
    SDLRenderer* m_renderer = nullptr;
    bool m_is_playing = false;
    int m_playback_id = 0;   // 播放代际号：作废旧播放线程延迟投递的结束回调
    QTimer* m_progress_timer = nullptr;
    QssManager* m_qss_manager = nullptr;

    // 自定义错误toast提示实现
    Fluent::FluentFlyout* m_toast_flyout = nullptr;
    Fluent::FluentLabel* m_toast_label = nullptr;
    QTimer* m_toast_timer = nullptr;
};
