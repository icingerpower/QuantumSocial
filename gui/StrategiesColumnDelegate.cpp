#include "StrategiesColumnDelegate.h"

#include <QAction>
#include <QCheckBox>
#include <QHBoxLayout>
#include <QMenu>
#include <QSignalBlocker>
#include <QTimer>
#include <QToolButton>
#include <QWidgetAction>

#include <functional>

#include "model/CreatorSearchKeywords.h"

namespace {

class StrategiesEditorWidget : public QToolButton
{
public:
    explicit StrategiesEditorWidget(QWidget *parent = nullptr)
        : QToolButton(parent)
    {
        setAutoFillBackground(true);
        setPopupMode(QToolButton::InstantPopup);
        setToolButtonStyle(Qt::ToolButtonTextOnly);

        m_menu = new QMenu(this);
        QAction *autoAction = m_menu->addAction(tr("Auto (All strategies — clear selection)"));
        connect(autoAction, &QAction::triggered, this, [this]() {
            setSelectedStrategies({});
            if (m_onChanged)
            {
                m_onChanged();
            }
        });
        m_menu->addSeparator();

        for (const QString &stratId : CreatorSearchKeywords::STRATEGY_IDS)
        {
            auto *holder = new QWidget(m_menu);
            auto *rowLayout = new QHBoxLayout(holder);
            rowLayout->setContentsMargins(8, 3, 10, 3);
            rowLayout->setSpacing(4);
            auto *cb = new QCheckBox(CreatorSearchKeywords::strategyDisplayLabel(stratId), holder);
            cb->setProperty("strategyId", stratId);
            rowLayout->addWidget(cb);
            connect(cb, &QCheckBox::toggled, this, [this](bool) {
                _updateButtonText();
                if (m_onChanged)
                {
                    m_onChanged();
                }
            });

            auto *wa = new QWidgetAction(m_menu);
            wa->setDefaultWidget(holder);
            m_menu->addAction(wa);
            m_boxes.append(cb);
        }

        setMenu(m_menu);
        _updateButtonText();
    }

    void setOnChanged(std::function<void()> cb) { m_onChanged = std::move(cb); }
    QMenu *popupMenu() const { return m_menu; }

    void setSelectedStrategies(const QStringList &strategyIds)
    {
        const QStringList norm = CreatorSearchKeywords::normalizeStrategies(strategyIds);
        for (QCheckBox *cb : m_boxes)
        {
            const QSignalBlocker blocker(cb);
            cb->setChecked(norm.contains(cb->property("strategyId").toString()));
        }
        _updateButtonText();
    }

    QStringList selectedStrategies() const
    {
        QStringList out;
        for (QCheckBox *cb : m_boxes)
        {
            if (cb->isChecked())
            {
                out << cb->property("strategyId").toString();
            }
        }
        return CreatorSearchKeywords::normalizeStrategies(out);
    }

private:
    void _updateButtonText()
    {
        setText(CreatorSearchKeywords::strategiesDisplayText(selectedStrategies()));
    }

    QMenu *m_menu = nullptr;
    QList<QCheckBox *> m_boxes;
    std::function<void()> m_onChanged;
};

} // namespace

StrategiesColumnDelegate::StrategiesColumnDelegate(int strategyColumn, QObject *parent)
    : QStyledItemDelegate(parent)
    , m_strategyColumn(strategyColumn)
{
}

QWidget *StrategiesColumnDelegate::createEditor(QWidget *parent,
                                                const QStyleOptionViewItem &option,
                                                const QModelIndex &index) const
{
    if (index.column() != m_strategyColumn)
    {
        return QStyledItemDelegate::createEditor(parent, option, index);
    }
    auto *editor = new StrategiesEditorWidget(parent);
    editor->setOnChanged([this, editor]() {
        emit const_cast<StrategiesColumnDelegate *>(this)->commitData(editor);
    });
    // Pop the multi-select menu open right away when the user clicks the cell
    QTimer::singleShot(0, editor, [editor]() {
        if (editor->isVisible())
        {
            editor->showMenu();
        }
    });
    connect(editor->popupMenu(), &QMenu::aboutToHide, this, [this, editor]() {
        emit const_cast<StrategiesColumnDelegate *>(this)->commitData(editor);
        emit const_cast<StrategiesColumnDelegate *>(this)->closeEditor(editor);
    });
    return editor;
}

void StrategiesColumnDelegate::setEditorData(QWidget *editor, const QModelIndex &index) const
{
    if (auto *se = dynamic_cast<StrategiesEditorWidget *>(editor))
    {
        se->setSelectedStrategies(index.data(CreatorSearchKeywords::RoleStrategiesList).toStringList());
        return;
    }
    QStyledItemDelegate::setEditorData(editor, index);
}

void StrategiesColumnDelegate::setModelData(QWidget *editor,
                                            QAbstractItemModel *model,
                                            const QModelIndex &index) const
{
    if (auto *se = dynamic_cast<StrategiesEditorWidget *>(editor))
    {
        model->setData(index, se->selectedStrategies(), Qt::EditRole);
        return;
    }
    QStyledItemDelegate::setModelData(editor, model, index);
}

void StrategiesColumnDelegate::updateEditorGeometry(QWidget *editor,
                                                    const QStyleOptionViewItem &option,
                                                    const QModelIndex &index) const
{
    if (index.column() == m_strategyColumn)
    {
        editor->setGeometry(option.rect);
        return;
    }
    QStyledItemDelegate::updateEditorGeometry(editor, option, index);
}

QSize StrategiesColumnDelegate::sizeHint(const QStyleOptionViewItem &option,
                                         const QModelIndex &index) const
{
    QSize s = QStyledItemDelegate::sizeHint(option, index);
    if (index.column() == m_strategyColumn)
    {
        s.setHeight(qMax(s.height(), 28));
    }
    return s;
}
