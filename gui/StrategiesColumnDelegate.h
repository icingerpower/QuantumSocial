#ifndef STRATEGIESCOLUMNDELEGATE_H
#define STRATEGIESCOLUMNDELEGATE_H

#include <QStyledItemDelegate>

// Multi-select checkable popup delegate for QTableView cells storing a
// QStringList of optional Creator Search strategy IDs.
// Clicking the cell opens a checkable dropdown menu where the user can check
// 0 ("Auto (All)"), 1, or multiple strategies in one go; every toggle commits
// immediately to the model.
class StrategiesColumnDelegate : public QStyledItemDelegate
{
    Q_OBJECT

public:
    explicit StrategiesColumnDelegate(int strategyColumn, QObject *parent = nullptr);

    QWidget *createEditor(QWidget *parent, const QStyleOptionViewItem &option,
                          const QModelIndex &index) const override;
    void setEditorData(QWidget *editor, const QModelIndex &index) const override;
    void setModelData(QWidget *editor, QAbstractItemModel *model,
                      const QModelIndex &index) const override;
    void updateEditorGeometry(QWidget *editor, const QStyleOptionViewItem &option,
                              const QModelIndex &index) const override;
    QSize sizeHint(const QStyleOptionViewItem &option,
                   const QModelIndex &index) const override;

private:
    int m_strategyColumn = 2;
};

#endif // STRATEGIESCOLUMNDELEGATE_H
