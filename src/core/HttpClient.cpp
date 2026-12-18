#include "HttpClient.h"
#include "NetworkContextPool.h"
#include "TaskRepository.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QDir>
#include <QDebug>

HttpClient::HttpClient(QObject* parent)
	: QObject(parent)
{
}

HttpClient* HttpClient::instance()
{
	static HttpClient* instance_obj = new HttpClient(QCoreApplication::instance());
	return instance_obj;
}

void HttpClient::downloadRequest(const QString& taskId, const QUrl& url,
	const QString& initialFileName, const QString& saveDir)
{
	auto* task = createDownloadTask(taskId, url, initialFileName, saveDir);
	task->headRequest();
}

DownloadTask* HttpClient::findTask(const QString& taskId)
{
	auto it = m_activeTasks.find(taskId);
	return (it != m_activeTasks.end()) ? it.value() : nullptr;
}

DownloadTask* HttpClient::createDownloadTask(const QString& taskId, const QUrl& url,
	const QString& initialFileName, const QString& saveDir)
{
	auto* task = new DownloadTask(taskId, url, initialFileName, saveDir);
	m_activeTasks.insert(taskId, task);

	connect(task, &DownloadTask::headRequestResult, this,
		[this](bool result, const QString& errorString,
			const QString& taskId,
			const QUrl& url,
			const QString& fileName,
			const QString& fullSavePath,
			const QString& tempFileDir,
			qint64 totalSize,
			bool supportsRange, int chunkCount) {
				if (result) {
					emit headRequestSuccess(taskId, url, fileName, fullSavePath, totalSize, supportsRange);

					TaskRepository repo;
					TaskRepository::TaskInfo info;
					info.taskId = taskId;
					info.url = url.toString();
					info.fileName = fileName;
					info.savePath = fullSavePath;
					info.tempFileDir = tempFileDir;
					info.totalSize = totalSize;
					info.supportsRange = supportsRange;
					info.chunkCount = chunkCount;
					repo.saveTask(info);

					auto* task = findTask(taskId);
					if (task) {
						task->start();
					}
					else {
						cleanTaskResources(taskId);
					}
				}
				else {
					cleanTaskResources(taskId);
					emit headRequestError(url, errorString);
				}
		}, Qt::QueuedConnection);
	// 连接下载进度更新信号
	connect(task, &DownloadTask::progressUpdate, this, [this](const QString& tid, qint64 received) {
		emit updateDownloadProgress(tid, received);
		});
	// 连接按钮状态更新信号
	connect(task, &DownloadTask::buttonUpdate, this, [this](const QString& tid, const QString& action) {
		emit updateButtonState(tid, action);
		});
	connect(task, &DownloadTask::downloadEnded, this, &HttpClient::handleResult);

	return task;
}

void HttpClient::handleResult(const QString& taskId, bool errorOccurred,
	const QString& errorString, const QString& savePath)
{
	if (errorOccurred) {
		qWarning() << "[HttpClient] 下载失败，任务ID：" << taskId << "\n错误：" << errorString;
		emit downloadFailed(taskId, savePath, errorString);
	}
	else {
		qDebug() << "[HttpClient] 下载成功，任务ID：" << taskId << " 保存路径：" << savePath;
		cleanTaskResources(taskId);
		emit downloadSucceeded(taskId, savePath);
	}
}

void HttpClient::cleanTaskResources(const QString& taskId)
{
	DownloadTask* task = findTask(taskId);
	if (task) {
		m_activeTasks.remove(taskId);
		task->deleteLater();
	}
}

void HttpClient::handleClickRequest(const QString& taskId, const QString& action) {

	auto* task = findTask(taskId);
	if (!task) {
		qWarning() << "[HttpClient] 收到任务 " << action << " 操作请求: 未找到任务 ID:" << taskId;
		return;
	}
	if (action == "pause") {
		task->pause();
	}
	else if (action == "resume") {
		task->resume();
	}
	else if (action == "cancel") {
		task->cancel();
	}
	else if (action == "retry") {
		task->retry();
	}
}

void HttpClient::loadUnfinishedTasks()
{
	TaskRepository repo;
	auto tasks = repo.loadAllTasks();
	for (const auto& task : tasks) {
		emit headRequestSuccess(task.taskId, QUrl(task.url), task.fileName,
			task.savePath, task.totalSize, task.supportsRange);
		emit updateDownloadProgress(task.taskId, task.downloadedBytes);
		if (task.taskId.isEmpty()) continue;
		if (task.state == static_cast<int>(TaskRepository::TaskState::Completed)) {
			emit updateButtonState(task.taskId, "success");
			continue;
		}

		int chunkCount = task.chunkCount > 0 ? task.chunkCount : 1;
		QString saveDir = QFileInfo(task.savePath).absolutePath();
		auto* c_task = createDownloadTask(task.taskId, QUrl(task.url), task.fileName, saveDir);
		c_task->setRestoreInfo(task.tempFileDir, task.savePath, task.totalSize, task.supportsRange, chunkCount);
		if (!task.chunksJson.isEmpty()) {
			c_task->restoreChunks(task.chunksJson);
		}

		if (task.state == static_cast<int>(TaskRepository::TaskState::Paused)) {
			c_task->markAsPaused();
			emit updateButtonState(task.taskId, "pause");
		}
		else if (task.state == static_cast<int>(TaskRepository::TaskState::Failed)) {
			c_task->markAsFailed();
			emit updateButtonState(task.taskId, "cancel");
		}
		else if (task.state == static_cast<int>(TaskRepository::TaskState::Downloading)) {
			c_task->start();
		}
	}
}

