#pragma once

#include <Fluent/FluentMenu.h>
#include <Fluent/FluentWidget.h>
#include <QMainWindow>
#include <Fluent/FluentMainWindow.h>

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

    Ui::MainWindow *ui;
    Fluent::FluentMenu* m_file_menu = nullptr;
    QString m_file_path;
};
