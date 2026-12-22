#pragma once

#include <Fluent/FluentMenu.h>
#include <Fluent/FluentWidget.h>
#include <QMainWindow>
#include <Fluent/FluentMainWindow.h>

#include <memory>
#include <thread>

#include "control.h"

class Player;
class VideoWidget;
class SDLRenderer;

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

private:
    void initSingalSlot();
    void showFileOpenInfo(QString&& title, QString&& info);
    void startPlayback(const QString& file_path);
    void stopPlayback();

    Ui::MainWindow *ui;
    Fluent::FluentMenu* m_file_menu = nullptr;
    QString m_file_path;
    Fluent::FluentWidget* m_player_widget = nullptr;
    Control* m_control = nullptr;
    VideoWidget* m_video_widget = nullptr;
    SDLRenderer* m_renderer = nullptr;

    // 播放器：run() 内部是阻塞事件循环，必须放在工作线程，避免卡住 Qt 界面
    std::unique_ptr<Player> m_player;
    std::thread m_player_thread;
};
