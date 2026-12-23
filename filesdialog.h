#pragma once

#include <QWidget>
#include <QStringListModel>
#include <qstringlistmodel.h>
#include "Fluent/FluentListView.h"
#include "Fluent/FluentWidget.h"


class FileListModel : public QStringListModel
{
public:
    using QStringListModel::QStringListModel;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override
    {
        if (role == Qt::ToolTipRole && index.isValid())
            return QStringListModel::data(index, Qt::DisplayRole);
        return QStringListModel::data(index, role);
    }
};

class FilesDialog : public QWidget
{
    Q_OBJECT

public:
    FilesDialog(QWidget* parent = nullptr);
    ~FilesDialog() = default;

    void setFilesList(const QStringList& files_list);
    void setCurentFile(int index);

private:
    // bool eventFilter(QObject* watched, QEvent* event);
    void setCurrentRow();

signals:
    void currentFileChanged(int);

private:
    QStringList m_files_list;
    QStringListModel * m_files_model = nullptr;
    int m_curent_index = 0;
    Fluent::FluentListView* m_file_view = nullptr;
};