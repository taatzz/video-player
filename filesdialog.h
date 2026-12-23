#pragma once

#include <QWidget>
#include <QStringListModel>
#include "Fluent/FluentListView.h"


class FilesDialog : public QWidget
{
    Q_OBJECT

public:
    FilesDialog(QWidget* parent = nullptr);
    ~FilesDialog() = default;

    void setFilesList(const QStringList& files_list);

signals:
    void currentFileChanged(int);

private:
    QStringList m_files_list;
    QStringListModel* m_files_model = nullptr;
    int m_current_index = 0;
    Fluent::FluentListView* m_file_view = nullptr;
};