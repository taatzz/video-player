#include "mainwindow.h"
#include "ui_mainwindow.h"
#include "control.h"

#include "Fluent/FluentMenuBar.h"
#include "Fluent/FluentMenu.h"
#include "Fluent/FluentToast.h"


#include <Fluent/FluentWidget.h>
#include <qstringliteral.h>
#include <QFileDialog>
#include <QVBoxLayout>

MainWindow::MainWindow(QWidget *parent)
    : Fluent::FluentMainWindow(parent)
    , ui(new Ui::MainWindow)
{
    setFluentTitleBarEnabled(true);
    setWindowTitle(QStringLiteral("视频播放器"));
    resize(960, 640);

    Fluent::FluentMenuBar* menu_bar = new Fluent::FluentMenuBar(this);
    m_file_menu = menu_bar->addFluentMenu(QStringLiteral("文件"));
    m_file_menu->addAction(QStringLiteral("打开"));
    this->setMenuBar(menu_bar);

    auto w = new Fluent::FluentWidget(this);
    w->setBackgroundRole(Fluent::FluentWidget::BackgroundRole::WindowBackground);
    auto layout = new QVBoxLayout(w);
    // 去掉默认边距，让控制栏及其顶部分隔线贴合窗口左右和底部边缘
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    // 上方播放区：占满剩余空间
    auto player_widget = new Fluent::FluentWidget(w);
    player_widget->setBackgroundRole(Fluent::FluentWidget::BackgroundRole::WindowBackground);
    player_widget->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    player_widget->setMinimumHeight(200);

    // 下方控制栏：固定高度，贴在底部
    auto control = new Control(w);

    layout->addWidget(player_widget, 1);
    layout->addWidget(control);
    this->setCentralWidget(w);

    // 初始化信号槽
    initSingalSlot();
}

MainWindow::~MainWindow()
{
    delete ui;
}

void MainWindow::initSingalSlot()
{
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
            }
        }
        else {
            showFileOpenInfo(
                QStringLiteral("错误"), 
                QStringLiteral("选择文件的路径为空，请重新选择")
            );
        }   
    });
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
