#pragma once
#include <QWidget>
#include <QElapsedTimer>
#include <qtmetamacros.h>

#include "volumedialog.h"
#include "filesdialog.h"

#include "Fluent/FluentWidget.h"
#include "Fluent/FluentFlyout.h"
#include "Fluent/FluentSlider.h"

class QFrame;
class QPushButton;

class Control : public Fluent::FluentWidget
{
    Q_OBJECT

public:
    enum class PlaybackState {
        Idle,      // 还没有加载视频：按钮禁用，显示“播放”
        Playing,   // 正在播放：按钮可点，显示“暂停”
        Paused,    // 已暂停：按钮可点，显示“播放”
    };

    Control(QWidget* parent = nullptr);
    ~Control();

    int volume() const { return m_volume; }
    void setVolume(int volume);
    void setFilesList(const QStringList& files_list);
    void setPlaybackState(PlaybackState state);
    PlaybackState playbackState() const { return m_state; }
    void setPrevEnable(bool enable);
    void setNextEnable(bool enable);
    void setFilesEnable(bool enable);
    void setVolumeEnable(bool enable);
    void setDuration(double duration);
    void setTime(double time);
    double time() { return m_time; }
    void nextFile();
    void prevFile();

signals:
    void playButtonClicked();
    void volumeChanged(int);
    void fileChanged(int);
    void seekRequested(double seconds);
    void fullscreenRequested();

private:
    void initSingalSlots();
    void updateSplitLineColor();
    void updateTimeLabel();
    void beginPendingSeek(double target);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;

private:
    VolumeDialog* m_volume_dialog = nullptr;
    FilesDialog* m_files_dialog = nullptr;
    Fluent::FluentSlider* m_time_slider = nullptr;
    Fluent::FluentLabel* m_time_label = nullptr;
    Fluent::FluentFlyout* m_volume_flyout = nullptr;
    Fluent::FluentFlyout* m_files_flyout = nullptr;
    QPushButton* m_volume_button = nullptr;
    QPushButton* m_fullscreen_button = nullptr;
    QPushButton* m_prev_button = nullptr;
    QPushButton* m_play_button = nullptr;
    QPushButton* m_next_button = nullptr;
    QPushButton* m_files_button = nullptr;
    QFrame* m_split_line = nullptr;
    int m_volume = 50;
    double m_time = 0.0;
    double m_duration = 0.0;
    bool m_seeking = false;   // 用户正在拖动/点击进度条
    bool m_updating = false;  // 程序正在更新进度条（用于屏蔽回环，但不能屏蔽滑块自身信号）
    bool m_seekPending = false;        // 已发出 seek，等待播放器真正到达目标位置
    double m_pendingSeekTarget = 0.0;  // 本次 seek 的目标秒数
    QElapsedTimer m_seekTimer;         // 防止播放器长时间未响应时进度条永久卡住
    PlaybackState m_state = PlaybackState::Idle;
};