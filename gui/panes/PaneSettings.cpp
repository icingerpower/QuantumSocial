#include "PaneSettings.h"
#include "ui_PaneSettings.h"

#include <QComboBox>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTableWidget>
#include <QVBoxLayout>

#include "AvailableCliTable.h"
#include "model/videogen/AbstractVideoGenerator.h"
#include "model/videogen/TableGenerationSettings.h"

PaneSettings::PaneSettings(TableGenerationSettings *generationSettings,
                           AvailableCliTable *availableClis,
                           QWidget *parent)
    : QWidget(parent)
    , ui(new Ui::PaneSettings)
    , m_generationSettings(generationSettings)
    , m_availableClis(availableClis ? availableClis : new AvailableCliTable(this))
{
    ui->setupUi(this);

    ui->tableViewClis->setModel(m_availableClis);
    ui->tableViewClis->horizontalHeader()->setStretchLastSection(true);
    ui->tableViewClis->resizeColumnToContents(AvailableCliTable::ColName);

    _buildRoutingUi();

    ui->tableViewGenerationSettings->setModel(m_generationSettings);
    ui->tableViewGenerationSettings->horizontalHeader()->setSectionResizeMode(
        TableGenerationSettings::IND_SETTING, QHeaderView::Stretch);
    ui->tableViewGenerationSettings->resizeColumnToContents(
        TableGenerationSettings::IND_GENERATOR);

    if (m_generationSettings)
    {
        connect(m_generationSettings, &TableGenerationSettings::routingChanged,
                this, &PaneSettings::_refreshRoutingUi);
        _refreshRoutingUi();
    }
}

PaneSettings::~PaneSettings()
{
    delete ui;
}

void PaneSettings::_buildRoutingUi()
{
    auto *group = new QGroupBox(
        tr("Video Generator Routing & Quota Failover (saved in working directory)"),
        this);
    group->setObjectName(QStringLiteral("groupVideoRouting"));
    auto *groupLayout = new QVBoxLayout(group);

    auto *topRow = new QHBoxLayout;
    auto *modeLabel = new QLabel(tr("Strategy:"), group);
    m_comboRoutingMode = new QComboBox(group);
    m_comboRoutingMode->setObjectName(QStringLiteral("comboVideoRoutingMode"));
    m_comboRoutingMode->addItem(
        tr("Primary first, then switch to next on quota limit"),
        static_cast<int>(TableGenerationSettings::RoutingMode::SequentialFailover));
    m_comboRoutingMode->addItem(
        tr("Weighted split (ponderated %), switch on quota limit"),
        static_cast<int>(TableGenerationSettings::RoutingMode::WeightedSplit));

    m_btnPresetFailover = new QPushButton(tr("Gemini → Flow on limit"), group);
    m_btnPresetFailover->setObjectName(QStringLiteral("btnPresetFailover"));
    m_btnPresetEqual = new QPushButton(tr("50 / 50 split"), group);
    m_btnPresetEqual->setObjectName(QStringLiteral("btnPresetEqualSplit"));

    topRow->addWidget(modeLabel);
    topRow->addWidget(m_comboRoutingMode, 1);
    topRow->addWidget(m_btnPresetFailover);
    topRow->addWidget(m_btnPresetEqual);
    groupLayout->addLayout(topRow);

    auto *hintLabel = new QLabel(
        tr("Set a weight for each registered video backend (0 disables it in Auto routing). "
           "If the sum is not 100, values are automatically ponderated (e.g. 80 and 80 = 50% / 50%)."),
        group);
    hintLabel->setWordWrap(true);
    groupLayout->addWidget(hintLabel);

    m_tableRoutingWeights = new QTableWidget(0, 3, group);
    m_tableRoutingWeights->setObjectName(QStringLiteral("tableVideoRoutingWeights"));
    m_tableRoutingWeights->setHorizontalHeaderLabels(
        {tr("Video Generator"), tr("Weight (%)"), tr("Effective Share")});
    m_tableRoutingWeights->verticalHeader()->setVisible(false);
    m_tableRoutingWeights->setSelectionMode(QAbstractItemView::NoSelection);
    m_tableRoutingWeights->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_tableRoutingWeights->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_tableRoutingWeights->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_tableRoutingWeights->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    m_tableRoutingWeights->setMaximumHeight(140);
    groupLayout->addWidget(m_tableRoutingWeights);

    m_labelRoutingSummary = new QLabel(group);
    m_labelRoutingSummary->setObjectName(QStringLiteral("labelVideoRoutingSummary"));
    m_labelRoutingSummary->setWordWrap(true);
    groupLayout->addWidget(m_labelRoutingSummary);

    // Insert right above the per-backend settings label/table
    if (auto *vLayout = qobject_cast<QVBoxLayout *>(layout()))
    {
        const int insertIdx = vLayout->indexOf(ui->labelInfo);
        if (insertIdx >= 0)
        {
            vLayout->insertWidget(insertIdx, group);
        }
        else
        {
            vLayout->addWidget(group);
        }
    }

    connect(m_comboRoutingMode, qOverload<int>(&QComboBox::currentIndexChanged),
            this, [this](int idx) {
        if (m_updatingRoutingUi || !m_generationSettings || idx < 0)
        {
            return;
        }
        const auto mode = static_cast<TableGenerationSettings::RoutingMode>(
            m_comboRoutingMode->itemData(idx).toInt());
        m_generationSettings->setRoutingMode(mode);
    });

    connect(m_btnPresetFailover, &QPushButton::clicked, this, [this]() {
        if (!m_generationSettings)
        {
            return;
        }
        m_generationSettings->setRoutingMode(
            TableGenerationSettings::RoutingMode::SequentialFailover);
        for (const QString &id : m_generationSettings->registeredGeneratorIds())
        {
            m_generationSettings->setUsageWeight(id, 100);
        }
    });

    connect(m_btnPresetEqual, &QPushButton::clicked, this, [this]() {
        if (!m_generationSettings)
        {
            return;
        }
        m_generationSettings->setRoutingMode(
            TableGenerationSettings::RoutingMode::WeightedSplit);
        const QStringList ids = m_generationSettings->registeredGeneratorIds();
        const int each = ids.isEmpty() ? 50 : qMax(1, 100 / ids.size());
        for (const QString &id : ids)
        {
            m_generationSettings->setUsageWeight(id, each);
        }
    });
}

void PaneSettings::_refreshRoutingUi()
{
    if (!m_generationSettings || !m_tableRoutingWeights || !m_comboRoutingMode)
    {
        return;
    }
    m_updatingRoutingUi = true;

    const int modeIdx = m_comboRoutingMode->findData(
        static_cast<int>(m_generationSettings->routingMode()));
    if (modeIdx >= 0)
    {
        const QSignalBlocker blocker(m_comboRoutingMode);
        m_comboRoutingMode->setCurrentIndex(modeIdx);
    }

    const auto &allGens = AbstractVideoGenerator::ALL_VIDEO_GENERATORS();
    const QStringList ids = m_generationSettings->registeredGeneratorIds();
    const QMap<QString, double> shares = m_generationSettings->effectivePercentages();

    // Rebuild rows if generator list changed, otherwise update values in-place
    bool needsRebuild = (m_tableRoutingWeights->rowCount() != ids.size());
    if (!needsRebuild)
    {
        for (int r = 0; r < ids.size(); ++r)
        {
            const auto *item = m_tableRoutingWeights->item(r, 0);
            if (!item || item->data(Qt::UserRole).toString() != ids[r])
            {
                needsRebuild = true;
                break;
            }
        }
    }

    if (needsRebuild)
    {
        m_tableRoutingWeights->setRowCount(ids.size());
        for (int r = 0; r < ids.size(); ++r)
        {
            const QString id = ids[r];
            const auto *gen = allGens.value(id);
            auto *nameItem = new QTableWidgetItem(gen ? gen->getName() : id);
            nameItem->setData(Qt::UserRole, id);
            m_tableRoutingWeights->setItem(r, 0, nameItem);

            auto *spin = new QSpinBox(m_tableRoutingWeights);
            spin->setObjectName(QStringLiteral("spinVideoWeight_") + id);
            spin->setRange(0, 10000);
            spin->setSuffix(QStringLiteral(" %"));
            spin->setValue(m_generationSettings->usageWeight(id));
            connect(spin, qOverload<int>(&QSpinBox::valueChanged),
                    this, [this, id](int value) {
                if (!m_updatingRoutingUi && m_generationSettings)
                {
                    m_generationSettings->setUsageWeight(id, value);
                }
            });
            m_tableRoutingWeights->setCellWidget(r, 1, spin);

            auto *shareItem = new QTableWidgetItem;
            shareItem->setTextAlignment(Qt::AlignCenter);
            m_tableRoutingWeights->setItem(r, 2, shareItem);
        }
        const int rowHeight = m_tableRoutingWeights->verticalHeader()->defaultSectionSize();
        const int headerHeight = m_tableRoutingWeights->horizontalHeader()->height();
        m_tableRoutingWeights->setMinimumHeight(
            qMin(140, headerHeight + qMax(1, ids.size()) * rowHeight + 8));
    }

    for (int r = 0; r < ids.size(); ++r)
    {
        const QString id = ids[r];
        const int rawWeight = m_generationSettings->usageWeight(id);
        if (auto *spin = qobject_cast<QSpinBox *>(m_tableRoutingWeights->cellWidget(r, 1)))
        {
            if (spin->value() != rawWeight)
            {
                const QSignalBlocker blocker(spin);
                spin->setValue(rawWeight);
            }
        }
        if (auto *shareItem = m_tableRoutingWeights->item(r, 2))
        {
            const double pct = shares.value(id, 0.0);
            if (rawWeight == 0 && pct <= 0.0)
            {
                shareItem->setText(tr("Disabled (0%)"));
            }
            else
            {
                shareItem->setText(QStringLiteral("%1%").arg(pct, 0, 'f', 1));
            }
        }
    }

    if (m_labelRoutingSummary)
    {
        m_labelRoutingSummary->setText(
            tr("Active Auto routing: %1").arg(m_generationSettings->routingSummary()));
    }

    m_updatingRoutingUi = false;
}
