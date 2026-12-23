#include "filesdialog.h"
#include <Fluent/FluentListView.h>

#include <QFileInfo>
#include <QVBoxLayout>
#include <qstringlistmodel.h>


FilesDialog::FilesDialog(QWidget* parent) : QWidget(parent)
{
    setWindowTitle(QStringLiteral("文件列表"));
    setFixedWidth(260); // 面板宽度（Flyout 会按内容自适应高度）

    auto root_layout = new QVBoxLayout(this);
    root_layout->setContentsMargins(0, 0, 0, 0);
    root_layout->setSpacing(0);

    m_file_view = new Fluent::FluentListView(this);
    m_file_view->setGridSize(QSize(260, 30));
    m_file_view->setViewMode(QListView::ListMode);
    m_file_view->setSelectionMode(QAbstractItemView::SingleSelection);
    m_file_view->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_file_view->setMinimumHeight(180);
    m_files_model = new QStringListModel(m_file_view);
    m_file_view->setModel(m_files_model);

    root_layout->addWidget(m_file_view);

    connect(m_file_view->selectionModel(), &QItemSelectionModel::currentChanged,
        this, [this](const QModelIndex& current, const QModelIndex&) {
            m_current_index = current.isValid() ? current.row() : -1;
            if (current.isValid()) emit currentFileChanged(m_current_index);
    });
}

void FilesDialog::setFilesList(const QStringList& files_list)
{
    m_files_list = files_list;

    // 列表里只显示文件名，完整路径仍保存在 m_files_list 中按行号对应
    QStringList display_names;
    display_names.reserve(files_list.size());
    for (const QString& path : files_list)
        display_names << QFileInfo(path).fileName();

    m_files_model->setStringList(display_names);
    m_current_index = -1;
}
