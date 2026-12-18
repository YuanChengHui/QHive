#pragma once

#include "ui_QHive.h"
#include "HttpClient.h"
#include "DownloadDialog.h"
#include "DownloadTaskItemWidget.h"

#include <QMainWindow>
#include <QScrollArea>
#include <QVBoxLayout>
#include <QAction>
#include <QPointer>
#include <QHash>

class QHive : public QMainWindow
{
	Q_OBJECT

public:
	explicit QHive(QWidget* parent = nullptr);
	~QHive() override;

private:
	void initToolbar();
	void initConnections();
	void updateSelectAllAction();

private slots:
	void openDownloadDialog();
	void pauseAllTasks();
	void resumeAllTasks();
	void removeTaskListItem();
	void createDownloadTask(const QString& taskId, const QUrl& taskUrl,
		const QString& fileName, const QString& fullSavePath,
		qint64 totalSize, bool supportsRange);

	void setButtonState(const QString& taskId, const QString& action);
	void handleFailure(const QString& taskId, const QString& savedPath, const QString& errorString);
	void handleSuccess(const QString& taskId, const QString& savedPath);

	void onSelectAllTriggered();
	void onCheckedStateChanged(bool checked);

private:
	Ui::QHiveClass ui;

	QAction* addDownload;
	QAction* removeTask;
	QAction* selectAll;
	QAction* pauseDownload;
	QAction* resumeDownload;
	HttpClient* httpClient;
	QPointer<DownloadDialog> downloadDialog;
	QScrollArea* m_downloadListArea;
	QVBoxLayout* m_downloadListLayout;

	int m_selectedCount = 0;	// 当前选中的任务数量
	QHash<QString, DownloadTaskItemWidget*> m_activeDownloads;	// 任务 ID 与对应的下载任务控件的映射
	QHash<QString, bool> m_taskResults;	// 记录每个任务的下载结果，true 表示成功，false 表示失败
};