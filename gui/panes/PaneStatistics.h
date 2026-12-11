#ifndef PANESTATISTICS_H
#define PANESTATISTICS_H

#include <QWidget>

#include <QCoro/QCoroTask>
#include <memory>

QT_BEGIN_NAMESPACE
namespace Ui { class PaneStatistics; }
QT_END_NAMESPACE

class FavoriteHooks;
class PreferredHashtags;
class QCheckBox;
class QLabel;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QTableWidget;
class QTimer;
class ResearchStore;
class StatisticsScheduler;
class TableAccounts;
class TableProjects;
class TableVideos;
class TableVideoStatistics;

class PaneStatistics : public QWidget
{
    Q_OBJECT

public:
    explicit PaneStatistics(TableVideos *videos, StatisticsScheduler *scheduler,
                            QWidget *parent = nullptr);
    explicit PaneStatistics(TableVideos *videos, StatisticsScheduler *scheduler,
                            TableAccounts *accounts, TableProjects *projects = nullptr,
                            QWidget *parent = nullptr,
                            PreferredHashtags *hashtags = nullptr,
                            FavoriteHooks *favoriteHooks = nullptr,
                            ResearchStore *researchStore = nullptr);
    ~PaneStatistics();

    TableVideoStatistics *statisticsModel() const;
    void refreshStrategyTables();

protected:
    void showEvent(QShowEvent *event) override;

private:
    Ui::PaneStatistics *ui;
    TableVideos *m_videos;
    StatisticsScheduler *m_scheduler;
    TableAccounts *m_accounts;
    TableProjects *m_projects;
    PreferredHashtags *m_hashtags = nullptr;
    FavoriteHooks *m_favoriteHooks = nullptr;
    ResearchStore *m_researchStore = nullptr;
    TableVideoStatistics *m_model;
    QCheckBox *m_chkAutoArchiveStrategies = nullptr;
    QLabel *m_lblStrategySummary = nullptr;
    QTableWidget *m_tableActiveStrategies = nullptr;
    QTableWidget *m_tableArchivedStrategies = nullptr;
    QPushButton *m_btnArchiveStrategy = nullptr;
    QPushButton *m_btnPutInTestAgain = nullptr;
    QPushButton *m_btnStopRetrieve = nullptr;
    QPushButton *m_btnToggleRetrieveLog = nullptr;
    QWidget *m_retrieveProgressBox = nullptr;
    QLabel *m_lblRetrieveStatus = nullptr;
    QProgressBar *m_progressRetrieve = nullptr;
    QPlainTextEdit *m_retrieveLogConsole = nullptr;
    QTimer *m_strategyRefreshTimer = nullptr;
    bool m_strategyTablesDirty = true;
    bool m_retrieving = false;
    std::shared_ptr<bool> m_retrieveCancelFlag;
    QCoro::Task<void> m_retrieveStatisticsTask;

    QCoro::Task<void> _retrieveStatistics();
    void _openSelectedPostInBrowser();
    void _archiveSelectedActiveStrategy();
    void _putSelectedArchivedStrategyInTestAgain();
};

#endif // PANESTATISTICS_H
