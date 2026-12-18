#include "QHive.h"
#include "TaskRepository.h"

#include <QDir>
#include <QList>
#include <QUuid>
#include <QDebug>
#include <QToolBar>
#include <QFileInfo>
#include <QMessageBox>
#include <QFileDialog>
#include <QStandardPaths>

QHive::QHive(QWidget* parent)
	: QMainWindow(parent), downloadDialog(nullptr)
{
	ui.setupUi(this);
	setWindowIcon(QIcon(":/icons/title.png"));
	initToolbar();

	// 设置下载列表区域
	m_downloadListArea = new QScrollArea(this);
	m_downloadListArea->setWidgetResizable(true);
	QWidget* containerWidget = new QWidget();
	m_downloadListLayout = new QVBoxLayout(containerWidget);
	m_downloadListLayout->setAlignment(Qt::AlignTop);
	m_downloadListArea->setWidget(containerWidget);
	setCentralWidget(m_downloadListArea);

	// 初始化 HttpClient 单例
	httpClient = HttpClient::instance();

	initConnections();
	httpClient->loadUnfinishedTasks();	// 加载未完成的下载任务
}

QHive::~QHive() = default;

void QHive::initToolbar()
{
	addDownload = new QAction(QIcon(":/icons/addbutton.png"), tr("添加下载任务"), this);
	ui.toolBar->addAction(addDownload);
	pauseDownload = new QAction(QIcon(":/icons/pausedownload.png"), tr("暂停下载"), this);
	ui.toolBar->addAction(pauseDownload);
	resumeDownload = new QAction(QIcon(":/icons/resumedownload.png"), tr("继续下载"), this);
	ui.toolBar->addAction(resumeDownload);
	selectAll = new QAction(QIcon(":/icons/unfullyselected.png"), tr("全选"), this);
	ui.toolBar->addAction(selectAll);
	removeTask = new QAction(QIcon(":/icons/removetask.png"), tr("清除下载任务"), this);
	ui.toolBar->addAction(removeTask);
}

void QHive::initConnections()
{
	connect(addDownload, &QAction::triggered, this, &QHive::openDownloadDialog);
	connect(pauseDownload, &QAction::triggered, this, &QHive::pauseAllTasks);
	connect(resumeDownload, &QAction::triggered, this, &QHive::resumeAllTasks);
	connect(removeTask, &QAction::triggered, this, &QHive::removeTaskListItem);
	connect(selectAll, &QAction::triggered, this, &QHive::onSelectAllTriggered);

	connect(httpClient, &HttpClient::headRequestError, this,
		[this](const QUrl& url, const QString& errorString) {
			qWarning() << "[QHive] HEAD 请求失败，任务URL："
				<< url.toString() << "\n错误：" << errorString;
			QMessageBox::critical(this, tr("请求错误"),
				tr("URL: %1\n错误信息:\n%2").arg(url.toString()).arg(errorString));
		});
	connect(httpClient, &HttpClient::headRequestSuccess, this, &QHive::createDownloadTask);

	connect(httpClient, &HttpClient::updateButtonState, this, &QHive::setButtonState);
	connect(httpClient, &HttpClient::updateDownloadProgress, this, [this](const QString& taskId, qint64 received)
		{
			auto* taskWidget = m_activeDownloads.value(taskId);
			if (taskWidget) {
				taskWidget->updateProgress(received);
			}
			else {
				qWarning() << "[QHive] 收到下载进度更新，但不存在对应的任务项，ID：" << taskId;
			}
		});

	connect(httpClient, &HttpClient::downloadFailed, this, &QHive::handleFailure);
	connect(httpClient, &HttpClient::downloadSucceeded, this, &QHive::handleSuccess);

}

void QHive::setButtonState(const QString& taskId, const QString& action) {
	auto* taskWidget = m_activeDownloads.value(taskId);
	if (!taskWidget) {
		qWarning() << "[QHive] 收到任务 " << action << " 操作更新按钮状态请求，但不存在对应的任务项，ID：" << taskId;
		return;
	}
	if (action == "pause") {
		taskWidget->setPauseState();
	}
	else if (action == "resume") {
		taskWidget->setDownloadingState();
	}
	else if (action == "cancel") {
		taskWidget->setFailedState();
	}
	else if (action == "retry") {
		m_taskResults[taskId] = false;	// 重置任务结果为未成功
		taskWidget->resetForRetry();
	}
	else if (action == "success") {
		m_taskResults[taskId] = true;
		taskWidget->setSuccessState();
	}
}

void QHive::openDownloadDialog()
{
	if (downloadDialog) {
		downloadDialog->raise();
		downloadDialog->activateWindow();
		return;
	}

	downloadDialog = new DownloadDialog(this);
	downloadDialog->setAttribute(Qt::WA_DeleteOnClose);

	connect(downloadDialog, &DownloadDialog::startDownload, this,
		[this](const QString& taskId, const QUrl& url,
			const QString& initialFilename, const QString& saveDir) {
				httpClient->downloadRequest(taskId, url, initialFilename, saveDir);
		});
	downloadDialog->show();
}

void QHive::createDownloadTask(const QString& taskId, const QUrl& taskUrl, const QString& fileName,
	const QString& fullSavePath, qint64 totalSize, bool supportsRange)
{
	if (m_activeDownloads.contains(taskId)) {
		qWarning() << "[QHive] 任务 ID 已存在，拒绝重复创建 UI:" << taskId;
		return;
	}
	auto* taskWidget = new DownloadTaskItemWidget(taskId, taskUrl, fileName,
		fullSavePath, totalSize, supportsRange, this);
	m_downloadListLayout->addWidget(taskWidget);
	m_activeDownloads.insert(taskId, taskWidget);
	m_taskResults.insert(taskId, false);

	connect(taskWidget, &DownloadTaskItemWidget::clickRequest, this,
		[this](const QString& taskId, const QString& action) {
			auto* taskWidget = m_activeDownloads.value(taskId);
			if (!taskWidget) {
				qWarning() << "[QHive] 收到任务 " << action << " 操作请求，但不存在对应的任务项，ID：" << taskId;
				return;
			}
			httpClient->handleClickRequest(taskId, action);
		});
	connect(taskWidget, &DownloadTaskItemWidget::checkedStateChanged, this, &QHive::onCheckedStateChanged);
}

void QHive::pauseAllTasks()
{
	if (m_selectedCount == 0 || m_activeDownloads.isEmpty()) return;

	QList<QString> toPause;
	for (auto it = m_activeDownloads.begin(); it != m_activeDownloads.end(); ++it) {
		if (it.value()->isChecked()) {
			if (it.value()->isDownloading() && !it.value()->isPaused()) {
				toPause.append(it.key());
			}
			else {
				it.value()->setCheckState(false);
			}
		}
	}
	if (toPause.isEmpty()) {
		QMessageBox::information(this, tr("没有正在下载项"), tr("请先选择要暂停的下载任务。"));
		return;
	}
	for (const QString& taskId : toPause) {
		httpClient->handleClickRequest(taskId, "pause");
	}
}

void QHive::resumeAllTasks()
{
	if (m_selectedCount == 0 || m_activeDownloads.isEmpty()) return;

	QList<QString> toResume;
	for (auto it = m_activeDownloads.begin(); it != m_activeDownloads.end(); ++it) {
		if (it.value()->isChecked()) {
			if (it.value()->isDownloading() && it.value()->isPaused()) {
				toResume.append(it.key());
			}
			else {
				it.value()->setCheckState(false);
			}
		}
	}
	if (toResume.isEmpty()) {
		QMessageBox::information(this, tr("没有暂停项"), tr("请先选择要恢复的下载任务。"));
		return;
	}
	for (const QString& taskId : toResume) {
		httpClient->handleClickRequest(taskId, "resume");
	}
}

void QHive::removeTaskListItem()
{
	if (m_selectedCount == 0 || m_activeDownloads.isEmpty()) return;

	QList<QString> toDelete;
	QList<QString> downloadingTasks;
	for (auto it = m_activeDownloads.begin(); it != m_activeDownloads.end(); ++it) {
		if (it.value()->isChecked()) {
			toDelete.append(it.key());
			if (it.value()->isDownloading()) {
				downloadingTasks.append(it.key());
			}
		}
	}
	// 如果有正在下载的任务，弹出确认对话框
	if (!downloadingTasks.isEmpty()) {
		int count = downloadingTasks.size();
		QMessageBox::StandardButton reply = QMessageBox::question(
			this, tr("确认删除"),
			tr("当前所选任务列表中还有 %1 个任务正在进行中，确定要删除这些任务吗？\n删除后下载将被取消。").arg(count),
			QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
		if (reply != QMessageBox::Yes) return;
	}

	for (const QString& taskId : toDelete) {
		DownloadTaskItemWidget* taskWidget = m_activeDownloads.value(taskId);
		if (!m_taskResults.value(taskId, false)) {
			httpClient->cleanTaskResources(taskId);
		}
		m_selectedCount = qMax(0, m_selectedCount - 1);

		m_downloadListLayout->removeWidget(taskWidget);
		m_activeDownloads.remove(taskId);
		m_taskResults.remove(taskId);
		taskWidget->deleteLater();
		taskWidget = nullptr;

		TaskRepository().deleteTask(taskId);
	}
	updateSelectAllAction();
}

void QHive::handleFailure(const QString& taskId, const QString& savedPath, const QString& errorString)
{
	auto* taskWidget = m_activeDownloads.value(taskId);
	if (taskWidget) {
		taskWidget->setFailedState();
		QMessageBox::critical(this, tr("下载失败"),
			tr("下载失败：\n文件：%1\n错误：%2").arg(savedPath, errorString));
	}
	else {
		qWarning() << "[QHive] 报告了下载失败，但不存在对应的任务项，ID：" << taskId;
	}
}

void QHive::handleSuccess(const QString& taskId, const QString& savedPath)
{
	auto* taskWidget = m_activeDownloads.value(taskId);
	if (taskWidget) {
		m_taskResults[taskId] = true;
		taskWidget->setSuccessState();
		QMessageBox::information(this, tr("下载成功"),
			tr("文件已成功保存至：\n%1").arg(savedPath));
	}
	else {
		qWarning() << "[QHive] 报告了下载成功，但不存在对应的任务项，ID：" << taskId;
	}
}

void QHive::onSelectAllTriggered()
{
	if (m_activeDownloads.isEmpty()) return;

	bool allChecked = (m_selectedCount == m_activeDownloads.size());
	for (auto* taskWidget : m_activeDownloads) {
		if (taskWidget->isChecked() == allChecked) {
			taskWidget->setCheckState(!allChecked);
		}
	}

	m_selectedCount = allChecked ? 0 : m_activeDownloads.size();
	updateSelectAllAction();
}

void QHive::onCheckedStateChanged(bool checked)
{
	if (checked) m_selectedCount = qMin<int>(m_selectedCount + 1, m_activeDownloads.size());
	else          m_selectedCount = qMax(0, m_selectedCount - 1);
	updateSelectAllAction();
}

void QHive::updateSelectAllAction()
{
	if (m_activeDownloads.isEmpty()) {
		selectAll->setIcon(QIcon(":/icons/unfullyselected.png"));
		selectAll->setText(tr("全选"));
		return;
	}
	bool allChecked = (m_selectedCount == m_activeDownloads.size());
	if (allChecked) {
		selectAll->setIcon(QIcon(":/icons/selectall.png"));
		selectAll->setText(tr("取消全选"));
	}
	else {
		selectAll->setIcon(QIcon(":/icons/unfullyselected.png"));
		selectAll->setText(tr("全选"));
	}
}