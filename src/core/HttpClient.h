#pragma once

#include "DownloadTask.h"

#include <QObject>
#include <QUrl>
#include <QHash>
#include <QNetworkAccessManager>

class HttpClient : public QObject
{
	Q_OBJECT

public:
	static HttpClient* instance();
	void downloadRequest(const QString& taskId, const QUrl& url,
		const QString& initialFileName, const QString& saveDir);
	void loadUnfinishedTasks();
	void handleClickRequest(const QString& taskId, const QString& action);
	void cleanTaskResources(const QString& taskId);

signals:
	void headRequestError(const QUrl& url, const QString& errorString);
	void headRequestSuccess(const QString& taskId, const QUrl& url,
		const QString& fileName,
		const QString& fullSavePath,
		qint64 totalSize,
		bool supportsRange);
	void updateButtonState(const QString& taskId, const QString& action);
	void updateDownloadProgress(const QString& taskId, qint64 received);
	void downloadFailed(const QString& taskId, const QString& savePath, const QString& errorString);
	void downloadSucceeded(const QString& taskId, const QString& savePath);

private slots:
	void handleResult(const QString& taskId, bool errorOccurred,
		const QString& errorString, const QString& savePath);

private:
	explicit HttpClient(QObject* parent = nullptr);
	~HttpClient() = default;
	HttpClient(const HttpClient&) = delete;
	HttpClient& operator=(const HttpClient&) = delete;

	DownloadTask* createDownloadTask(const QString& taskId, const QUrl& url,
		const QString& initialFileName, const QString& saveDir);

	DownloadTask* findTask(const QString& taskId);
	QHash<QString, DownloadTask*> m_activeTasks;	// 任务 ID 与对应的下载任务对象的映射
};