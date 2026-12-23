#include "mainwindow.h"
#include "ui_mainwindow.h"
#include "control.h"
#include "video_widget.h"
#include "core/player.h"
#include "core/SDLRenderer.h"
#include "qssmanager.h"

#include "Fluent/FluentMenuBar.h"
#include "Fluent/FluentMenu.h"
#include "Fluent/FluentToast.h"

#include <Fluent/FluentWidget.h>
#include <QDebug>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QTimer>
#include <QVBoxLayout>
#include <QStandardPaths>
#include <qstringliteral.h>

MainWindow::MainWindow(QWidget *parent)
    : Fluent::FluentMainWindow(parent)
    , ui(new Ui::MainWindow)
{
    setFluentTitleBarEnabled(true);
    setWindowTitle(QStringLiteral("视频播放器"));
    resize(960, 640);

    Fluent::FluentMenuBar* menu_bar = new Fluent::FluentMenuBar(this);
    m_file_menu = menu_bar->addFluentMenu(QStringLiteral("文件"));
    m_file_menu->addAction(QStringLiteral("打开文件"));
    m_file_menu->addAction(QStringLiteral("打开文件夹"));
    this->setMenuBar(menu_bar);

    auto w = new Fluent::FluentWidget(this);
    w->setBackgroundRole(Fluent::FluentWidget::BackgroundRole::WindowBackground);
    auto layout = new QVBoxLayout(w);
    // 去掉默认边距，让控制栏及其顶部分隔线贴合窗口左右和底部边缘
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    // 上方播放区：占满剩余空间
    m_player_widget = new Fluent::FluentWidget(w);
    m_player_widget->setBackgroundRole(Fluent::FluentWidget::BackgroundRole::WindowBackground);
    m_player_widget->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    m_player_widget->setMinimumHeight(200);

    // 视频画布：提供原生窗口句柄给 SDLRenderer 渲染
    auto* player_layout = new QVBoxLayout(m_player_widget);
    player_layout->setContentsMargins(0, 0, 0, 0);
    player_layout->setSpacing(0);
    m_video_widget = new VideoWidget(m_player_widget);
    player_layout->addWidget(m_video_widget);

    // 下方控制栏：固定高度，贴在底部
    m_control = new Control(w);
    m_control->setFilesEnable(false);
    m_control->setNextEnable(false);
    m_control->setPrevEnable(false);

    layout->addWidget(m_player_widget, 1);
    layout->addWidget(m_control);
    this->setCentralWidget(w);

    // FluentMainWindow 的窗口边框遮罩（FluentMainWindowBorderOverlay）铺满整个内容区，
    // 它原本是 Qt 的无窗口控件，只设置了 WA_TransparentForMouseEvents。引入原生视频窗口
    // （VideoWidget）后，Qt 会把同一层级的控件提升为原生 HWND，遮罩也变成覆盖全窗口的
    // 最上层原生子窗口：既会拦截真实鼠标输入（控件点不动），又会在视频区域画出黑块。
    // 这里直接隐藏该遮罩，牺牲窗口外沿的装饰描边，保证原生视频画面和输入事件正常。
    if (auto* overlay = findChild<QWidget*>(QStringLiteral("FluentMainWindowBorderOverlay")))
        overlay->hide();

    // 加载并监听通用按钮样式文件：保存 buttons.qss 后自动重新应用到主窗口及所有子控件
    m_qss_manager = new QssManager(this);
    m_qss_manager->watchFile(QssManager::resolveStyleFile(QStringLiteral("buttons.qss")));
    m_qss_manager->addTarget(this);

    // 初始化信号槽
    initSingalSlot();
}

MainWindow::~MainWindow()
{
    // 先停掉播放线程并等待退出，再销毁 Player（含 SDLRenderer）和 Qt 控件
    stopPlayback();
    delete ui;
}

void MainWindow::startPlayback(const QString& file_path)
{
    stopPlayback();

    // SDL 绑定到 VideoWidget 的原生窗口，窗口尺寸/位置/销毁由 Qt 负责
    auto renderer = std::make_unique<SDLRenderer>(m_video_widget->nativeHandle());
    m_renderer = renderer.get();

    m_player = std::make_unique<Player>();
    m_player->SetVideoOutput(std::move(renderer));

    const int playback_id = ++m_playback_id;

    // 媒体初始化完成后（ffmpeg_init 结束）才有时长，回调在播放线程触发，
    // 这里转投回 GUI 线程更新进度条范围
    m_player->SetMediaReadyCallback([this, playback_id](const MediaInfo& info) {
        QMetaObject::invokeMethod(this, [this, playback_id, info] {
            if (playback_id != m_playback_id || !m_control)
                return;
            m_control->setDuration(info.duration);
            m_control->setTime(0.0);
        }, Qt::QueuedConnection);
    });

    m_is_playing = true;
    if (m_control)
        m_control->setPlaybackState(Control::PlaybackState::Playing);
    if (m_progress_timer)
        m_progress_timer->start();

    const std::string path = file_path.toStdString();
    m_player_thread = std::thread([this, path, playback_id] {
        const int ret = m_player->run(path);
        if (ret < 0)
            qWarning() << "播放失败，返回码:" << ret;

        // 播放结束（正常播完 EOF 或初始化失败）：切回空闲状态；
        // 用代际号过滤掉已经被 stopPlayback / 新播放作废的旧回调。
        QMetaObject::invokeMethod(this, [this, playback_id] {
            if (playback_id != m_playback_id)
                return;
            m_is_playing = false;
            if (m_progress_timer)
                m_progress_timer->stop();
            if (m_control)
                m_control->setPlaybackState(Control::PlaybackState::Idle);
        }, Qt::QueuedConnection);
    });
}

void MainWindow::stopPlayback()
{
    ++m_playback_id;        // 作废旧播放线程可能排队的结束回调
    m_renderer = nullptr;
    if (m_player) {
        m_player->Post(PlayerCommand::Stop);
        if (m_player_thread.joinable())
            m_player_thread.join();
        m_player.reset();
    } else if (m_player_thread.joinable()) {
        m_player_thread.join();
    }
    m_is_playing = false;
    if (m_progress_timer)
        m_progress_timer->stop();
    if (m_control) {
        m_control->setPlaybackState(Control::PlaybackState::Idle);
        m_control->setDuration(0.0);
        m_control->setTime(0.0);
    }
}


void MainWindow::initSingalSlot()
{
    // 定时轮询播放位置更新进度条（GetProgress 内部只读原子量，线程安全）
    m_progress_timer = new QTimer(this);
    m_progress_timer->setInterval(100);
    connect(m_progress_timer, &QTimer::timeout, this, [this] {
        if (!m_player || !m_control)
            return;
        PlaybackProgress progress;
        m_player->GetProgress(&progress);
        m_control->setTime(progress.position);
    });

    connect(m_video_widget, &VideoWidget::sizeChanged, this, [this](int w, int h) {
        if (m_renderer)
            m_renderer->RequestResize(w, h);
    });
    // 打开文件信号槽处理
    connect(m_file_menu->actions()[0], &QAction::triggered, this, [this] {
        // 打开文件的逻辑
        QString file_name = QFileDialog::getOpenFileName(this, 
            QStringLiteral("打开文件"), 
            QString(), 
            QStringLiteral("所有文件 (*.*)")
        );
        if (!file_name.isEmpty()) {
            // 处理打开的文件
            m_file_path = file_name;
            qInfo() << "Opened file:" << file_name;
            auto string_list = file_name.split("/");
            auto file_name = string_list[string_list.size() - 1];
            auto idx = file_name.indexOf(".");
            if(idx == -1 || file_name.sliced(idx + 1) != "mp4")
            {
                showFileOpenInfo(
                    QStringLiteral("错误"), 
                    QStringLiteral("选择的文件格式错误，请重新选择")
                );
            }
            else
            {
                setWindowTitle(QStringLiteral("视频播放器-") + file_name);
                startPlayback(m_file_path);
                m_control->setFilesEnable(false);
            }
        }
        else {
            showFileOpenInfo(
                QStringLiteral("错误"), 
                QStringLiteral("选择文件的路径为空，请重新选择")
            );
        }   
    });
    // 打开文件夹信号槽处理
    connect(m_file_menu->actions()[1], &QAction::triggered, this, [this] {
        // 默认定位到系统“文档”目录，也可以改成上一次打开并保存的路径
        QString defaultDir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);

        QString folderPath = QFileDialog::getExistingDirectory(
            this,
            QStringLiteral("选择文件夹"),
            defaultDir,
            QFileDialog::ShowDirsOnly | QFileDialog::DontResolveSymlinks
        );

        if (folderPath.isEmpty()) {
            return; // 用户点击了取消或直接关闭窗口，必须判空
        }
        processFolder(folderPath);
        m_control->setFilesList(m_files_list);
        m_control->setFilesEnable(true);
        m_control->setNextEnable(true);
    });
    connect(m_control, &Control::fileChanged, this, [this](int index) {
        if(index < 0 || index >= m_files_list.size()) return;
        m_file_path = m_files_list[index];
        setWindowTitle(QStringLiteral("视频播放器-") + QFileInfo(m_file_path).fileName());
        startPlayback(m_file_path);
        if(index == m_files_list.size() - 1) m_control->setNextEnable(false);
        else m_control->setNextEnable(true);
        if(index == 0) m_control->setPrevEnable(false);
        else m_control->setPrevEnable(true);
    });
    // 暂停/播放：以 MainWindow 中的 m_is_playing 为准，按钮状态同步交给 Control
    connect(m_control, &Control::playButtonClicked, this, [this] {
        if (!m_player) return;
        if (m_is_playing) {
            m_player->Post(PlayerCommand::Pause);
            m_is_playing = false;
            m_control->setPlaybackState(Control::PlaybackState::Paused);
            if (m_progress_timer)
                m_progress_timer->stop();     // 暂停时不需要继续刷新进度
        } else {
            m_player->Post(PlayerCommand::Play);
            m_is_playing = true;
            m_control->setPlaybackState(Control::PlaybackState::Playing);
            if (m_progress_timer)
                m_progress_timer->start();
        }
    });
    // 拖动/点击进度条跳转
    connect(m_control, &Control::seekRequested, this, [this](double seconds) {
        if (!m_player) return;
        m_player->Post(PlayerCommand::SeekTo, seconds);
    });
    // 音量调整（Control 侧是 0~100，Player 侧需要 0.0~1.0）
    connect(m_control, &Control::volumeChanged, this, [this](int volume) {
        if (!m_player) return;
        m_player->Post(PlayerCommand::SetVolume, volume / 100.0);
    });
}

void MainWindow::processFolder(const QString& folder_path)
{
    m_files_list.clear();

    QDir dir(folder_path);
    // 只收集当前文件夹下一层的 mp4 文件（不递归，兼容大小写扩展名），
    // 这里只拿列表，不要在这里调用 startPlayback，否则会在 GUI 线程里
    // 反复启动/停止播放线程（join 阻塞）导致界面卡死。
    const QFileInfoList fileList = dir.entryInfoList(
        { QStringLiteral("*.mp4"), QStringLiteral("*.MP4") },
        QDir::Files | QDir::Readable,
        QDir::Name | QDir::IgnoreCase
    );

    for (const QFileInfo& info : fileList)
        m_files_list.append(info.absoluteFilePath());
}

void MainWindow::showFileOpenInfo(QString&& title, QString&& info)
{
    Fluent::FluentToast::showToast(
        this,
        title,
        info,
        Fluent::FluentToast::Position::TopCenter,
        2400
    );
}
