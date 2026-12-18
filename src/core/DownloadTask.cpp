#include "DownloadTask.h"
#include "HeadRequest.h"
#include "DownloadRequest.h"
#include "NetworkContextPool.h"
#include "FileWriterPool.h"
#include "GlobalConcurrency.h"
#include "TaskRepository.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonDocument>
#include <QTimer>
#include <QtConcurrent>
#include <QDebug>

#include <QRegularExpression>
#include <QMimeDatabase>
#include <QMimeType>
#include <QStorageInfo>

DownloadTask::DownloadTask(const QString& taskId, const QUrl& url,
	const QString& initialFileName, const QString& saveDir, QObject* parent)
	: QObject(parent)
	, m_taskId(taskId)
	, m_url(url)
	, m_fileName(initialFileName)
	, m_saveDir(saveDir) {
}

DownloadTask::~DownloadTask()
{
	if (m_progressTimer) m_progressTimer->stop();
	if (m_dbSaveTimer) m_dbSaveTimer->stop();

	for (auto req : m_activeRequests) {
		if (req) {
			g_downloadSemaphore.release(); // 回收该请求占用的信号量
			QMetaObject::invokeMethod(req, "doAbort", Qt::QueuedConnection);
		}
	}
	m_activeRequests.clear();
	for (auto it = m_chunks.begin(); it != m_chunks.end(); ++it) {
		FileWriterPool::instance()->closeFileBlocking(it.value().tempFilePath);
	}
	cleanupTempFiles();
}

static int getOptimalChunkCount(qint64 totalSize)
{
	constexpr qint64 MIN_CHUNK_SIZE = 4 * 1024 * 1024;    // 4MB
	constexpr qint64 MAX_CHUNK_SIZE = 32 * 1024 * 1024;   // 32MB
	constexpr int MIN_CHUNKS = 1;
	constexpr int MAX_CHUNKS = 16;

	if (totalSize <= 0) return 1;

	// 先按最大分片算最小分片数
	int minChunks = static_cast<int>((totalSize + MAX_CHUNK_SIZE - 1) / MAX_CHUNK_SIZE);
	// 再按最小分片算最大分片数
	int maxChunks = static_cast<int>((totalSize + MIN_CHUNK_SIZE - 1) / MIN_CHUNK_SIZE);

	// 在 [minChunks, maxChunks] 内选最优
	int chunks = std::clamp(8, minChunks, maxChunks);  // 默认目标 8 个分片
	chunks = std::clamp(chunks, MIN_CHUNKS, MAX_CHUNKS);
	return chunks;
}

static QString formatBytes(qint64 bytes)
{
	if (bytes < 1024) return QString("%1 B").arg(bytes);
	if (bytes < 1024 * 1024) return QString("%1 KB").arg(bytes / 1024.0, 0, 'f', 2);
	if (bytes < 1024 * 1024 * 1024) return QString("%1 MB").arg(bytes / (1024.0 * 1024), 0, 'f', 2);
	return QString("%1 GB").arg(bytes / (1024.0 * 1024 * 1024), 0, 'f', 2);
}

bool DownloadTask::checkDiskSpace(qint64 requiredBytes, QString& errorString)
{
	QStorageInfo storageInfo(m_saveDir);
	if (!storageInfo.isValid()) {
		errorString = tr("无法获取磁盘信息: %1").arg(m_saveDir);
		return false;
	}
	qint64 availableBytes = storageInfo.bytesAvailable();
	if (availableBytes < requiredBytes) {
		errorString = QString("[ %1 ] 磁盘空间不足。需要 %2 ，可用 %3。")
			.arg(m_saveDir)
			.arg(formatBytes(requiredBytes))
			.arg(formatBytes(availableBytes));
		return false;
	}
	return true;
}

QString DownloadTask::parseFileName(const QByteArray& contentDisposition, const QByteArray& contentType)
{
	QString fileName = m_fileName;

	if (!contentDisposition.isEmpty()) {
		QRegularExpression rx(R"(filename[^;\n=\r]*=((['])[^']*\2|[^;\n\r]*))");
		QRegularExpressionMatch match = rx.match(QString::fromUtf8(contentDisposition));
		if (match.hasMatch()) {
			QString name = match.captured(1).trimmed();
			if (name.startsWith(QLatin1Char('"')) && name.endsWith(QLatin1Char('"'))) {
				name = name.mid(1, name.length() - 2);
			}
			if (!name.isEmpty()) fileName = name;
		}
	}

	if (fileName.isEmpty()) fileName = "download";

	QFileInfo fileInfo(fileName);
	if (fileInfo.completeSuffix().isEmpty() && !contentType.isEmpty()) {
		QMimeDatabase mimeDb;
		QMimeType mimeType = mimeDb.mimeTypeForName(QString::fromUtf8(contentType));
		if (mimeType.isValid()) {
			QString suffix = mimeType.preferredSuffix();
			if (!suffix.isEmpty()) fileName += "." + suffix;
		}
	}

	return fileName;
}

QString DownloadTask::generateUniqueFileName()
{
	QFileInfo fileInfo(m_saveDir + m_fileName);
	if (!fileInfo.exists()) return m_fileName;

	QString baseName = fileInfo.baseName();
	QString suffix = fileInfo.completeSuffix();
	int count = 1;
	QString newFileName;

	do {
		if (suffix.isEmpty()) {
			newFileName = QString("%1(%2)").arg(baseName).arg(count);
		}
		else {
			newFileName = QString("%1(%2).%3").arg(baseName).arg(count).arg(suffix);
		}
		count++;
	} while (QFileInfo(m_saveDir + newFileName).exists());

	return newFileName;
}

void DownloadTask::headRequest()
{
	HeadRequest* headReq = new HeadRequest(m_url);

	connect(headReq, &HeadRequest::failed, this,
		[this](const QString& error) {
			m_isFailed = true;
			emit headRequestResult(false, error, m_taskId, m_url, QString(), QString(), QString(), 0, false, 0);
		}, Qt::QueuedConnection);

	connect(headReq, &HeadRequest::headersReady, this,
		[this](qint64 totalSize, const QByteArray& contentDisposition,
			const QByteArray& contentType, bool supportsRange) {
				if (totalSize > 0) {
					QString err;
					if (!checkDiskSpace(totalSize, err)) {
						m_isFailed = true;
						emit headRequestResult(false, err, m_taskId, m_url, QString(), QString(), QString(), 0, false, 0);
						return;
					}
				}

				m_fileName = parseFileName(contentDisposition, contentType);
				m_fileName = generateUniqueFileName();
				m_savePath = m_saveDir + m_fileName;

				m_totalSize = totalSize;
				m_supportsRange = supportsRange;
				m_chunkCount = (totalSize > 0 && supportsRange) ? getOptimalChunkCount(totalSize) : 1;
				initTempDir();	// 初始化临时目录
				initChunks();	// 初始化分片信息
				m_isFailed = false;
				emit headRequestResult(true, QString(), m_taskId, m_url, m_fileName, m_savePath, m_tempDir, m_totalSize, m_supportsRange, m_chunkCount);
		}, Qt::QueuedConnection);

	NetworkContextPool::instance()->submit(headReq);
}

void DownloadTask::initTempDir() {
	// 临时文件目录
	QString appDataDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
	if (appDataDir.isEmpty()) {
		// 如果无法获取应用数据目录，则使用应用程序所在目录
		appDataDir = QCoreApplication::applicationDirPath();
	}
	m_tempDir = appDataDir + "/chunks/" + m_taskId;
	if (!QDir().mkpath(m_tempDir)) {
		QFileInfo saveInfo(m_savePath);
		m_tempDir = saveInfo.absolutePath() + "/" + saveInfo.baseName() + "_tmp";
		QDir().mkpath(m_tempDir);
	}
}

void DownloadTask::initTimer() {
	if (m_progressTimer || m_dbSaveTimer) return;   // 已经初始化过
	// 进度更新定时器
	m_progressTimer = new QTimer(this);
	m_progressTimer->setInterval(300);
	connect(m_progressTimer, &QTimer::timeout, this, [this]() {
		emit progressUpdate(m_taskId, totalDownloaded());
		});
	// 数据库保存定时器
	m_dbSaveTimer = new QTimer(this);
	m_dbSaveTimer->setInterval(3000);
	connect(m_dbSaveTimer, &QTimer::timeout, this, [this]() {
		if (m_isPaused || m_isEnded) return;
		updateStateToDatabase(static_cast<int>(TaskRepository::TaskState::Downloading));
		});
}

void DownloadTask::initChunks()
{
	if (!m_chunks.isEmpty()) return;

	// 如果不支持分片下载或总大小未知，则创建单个分片
	if (!m_supportsRange || m_totalSize <= 0) {
		ChunkInfo info;
		info.id = 0;
		info.startByte = 0;
		info.endByte = (m_totalSize > 0) ? (m_totalSize - 1) : -1;
		info.tempFilePath = m_tempDir + "/chunk_0.part";
		m_chunks.insert(0, info);
		return;
	}

	// 计算每个分片的大小
	qint64 chunkSize = m_totalSize / m_chunkCount;
	if (chunkSize < 1) chunkSize = 1;

	qint64 offset = 0;
	for (int i = 0; i < m_chunkCount; ++i) {
		ChunkInfo info;
		info.id = i;
		info.startByte = offset;
		if (i == m_chunkCount - 1) {
			info.endByte = m_totalSize - 1;
		}
		else {
			info.endByte = offset + chunkSize - 1;
		}
		info.tempFilePath = m_tempDir + QString("/chunk_%1.part").arg(i);
		m_chunks.insert(i, info);
		offset += chunkSize;
	}
}

bool DownloadTask::dispatchChunk(int chunkId)
{
	if (m_isPaused || m_isFailed || m_isEnded) return true; // 不需要再调度

	auto it = m_chunks.find(chunkId);
	if (it == m_chunks.end()) return true;

	if (m_activeRequests.contains(chunkId)) return true; // 已经在下载中

	ChunkInfo& chunk = it.value();

	qint64 alreadyDownloaded = m_chunkDownloaded.value(chunkId, 0);
	if (alreadyDownloaded < 0) alreadyDownloaded = 0;
	if (alreadyDownloaded == 0) {
		alreadyDownloaded = QFileInfo(chunk.tempFilePath).size();
		if (alreadyDownloaded < 0) alreadyDownloaded = 0;
	}

	// 已经下载完整，直接标记成功
	if (chunk.endByte >= chunk.startByte &&
		alreadyDownloaded >= chunk.endByte - chunk.startByte + 1) {
		chunk.downloaded = alreadyDownloaded;
		chunk.isSuccessful = true;
		chunk.isEnded = true;
		chunk.errorString.clear();
		if (!m_successfulChunks.contains(chunkId))
			m_successfulChunks.enqueue(chunkId);
		checkCompletion();
		return true;
	}

	m_chunkDownloaded[chunkId] = alreadyDownloaded;
	qint64 start = chunk.startByte + alreadyDownloaded;
	m_chunkBaseDownloaded[chunkId] = alreadyDownloaded;

	// 非阻塞获取信号量
	if (!g_downloadSemaphore.tryAcquire(1)) {
		if (!m_pendingChunks.contains(chunkId))
			m_pendingChunks.enqueue(chunkId);
		return false;   // 通知调度循环：暂时没资源，停止派发
	}

	DownloadRequest* request = new DownloadRequest(
		m_url, start, chunk.endByte, chunk.tempFilePath, chunkId, m_taskId);

	connect(request, &DownloadRequest::dataProgressUpdate, this, &DownloadTask::onChunkData);
	connect(request, &DownloadRequest::finished, this, &DownloadTask::onChunkFinished);

	m_activeRequests.insert(chunkId, request);
	NetworkContextPool::instance()->submit(request);
	return true;
}

void DownloadTask::start()
{
	if (m_tempDir.isEmpty()) initTempDir();
	if (m_chunks.isEmpty()) initChunks();
	initTimer();
	if (m_pendingChunks.isEmpty() && m_successfulChunks.isEmpty() && m_failedChunks.isEmpty()) {
		for (auto it = m_chunks.begin(); it != m_chunks.end(); ++it) {
			m_pendingChunks.enqueue(it.key());
		}
	}

	updateStateToDatabase(static_cast<int>(TaskRepository::TaskState::Downloading));
	m_progressTimer->start();	// 启动进度更新定时器
	m_dbSaveTimer->start();	// 启动数据库保存定时器
	// 循环调度分片下载
	while (!m_pendingChunks.isEmpty() && m_activeRequests.size() < m_chunkCount) {
		int chunkId = m_pendingChunks.dequeue();
		if (!dispatchChunk(chunkId)) {
			m_pendingChunks.prepend(chunkId); // 放回队头，等信号量释放后再调度
			break;
		}
	}
	// 检查是否所有分片已经下载完成，恢复下载时的情况
	checkCompletion();
}

void DownloadTask::onChunkData(int chunkId, const QByteArray& data, qint64 received)
{
	// 更新临时文件已下载字节数
	auto it = m_chunks.find(chunkId);
	if (it == m_chunks.end()) return;
	FileWriterPool::instance()->write(it.value().tempFilePath, data);
	// 更新已下载字节数
	qint64 base = m_chunkBaseDownloaded.value(chunkId, 0);
	m_chunkDownloaded[chunkId] = base + received;
}

void DownloadTask::onChunkFinished(int chunkId, bool success, const QString& error)
{
	auto reqIt = m_activeRequests.find(chunkId);
	if (reqIt != m_activeRequests.end()) {
		m_activeRequests.erase(reqIt);
	}
	g_downloadSemaphore.release();
	m_chunkBaseDownloaded.remove(chunkId);

	auto it = m_chunks.find(chunkId);
	if (it == m_chunks.end()) return;
	ChunkInfo& chunk = it.value();

	if (success) {
		chunk.downloaded = m_chunkDownloaded.value(chunkId, 0);
		chunk.isSuccessful = true;
		chunk.isEnded = true;
		chunk.errorString.clear();
		m_successfulChunks.enqueue(chunkId);
		checkCompletion();
	}
	else {	// 下载暂停、取消
		if (error == tr("已取消/已暂停")) {
			if (m_isEnded) {
				// 任务已取消/结束，保留失败记录，供 retry 使用
				chunk.errorString = error;
				chunk.isEnded = true;
				if (!m_failedChunks.contains(chunkId))
					m_failedChunks.enqueue(chunkId);
			}
			else if (m_isPaused) {
				// 仍在暂停：回到 pending，等 resume
				chunk.isEnded = false;
				chunk.errorString.clear();
				if (!m_pendingChunks.contains(chunkId))
					m_pendingChunks.enqueue(chunkId);
			}
			else {
				// 暂停后已恢复，abort 回调迟到：直接重新排 pending，底部调度会派发
				chunk.isEnded = false;
				chunk.errorString.clear();
				if (!m_pendingChunks.contains(chunkId))
					m_pendingChunks.enqueue(chunkId);
			}
		}
		else {	// 网络错误或其他错误，尝试重试
			if (!m_isFailed && chunk.retryCount < 3) {
				chunk.retryCount++;
				int delay = 1000 * (1 << (chunk.retryCount - 1));
				QTimer::singleShot(delay, this, [this, chunkId]() {
					if (m_isEnded) {
						// 任务已取消/结束，把分片放进 failed 供 retry 使用
						auto it = m_chunks.find(chunkId);
						if (it != m_chunks.end()) {
							it.value().isEnded = true;
							it.value().errorString = tr("已取消/已暂停");
							if (!m_failedChunks.contains(chunkId))
								m_failedChunks.enqueue(chunkId);
						}
						return;
					}
					if (m_isPaused) {
						// 暂停期间，回 pending，等 resume 统一调度
						if (!m_pendingChunks.contains(chunkId))
							m_pendingChunks.enqueue(chunkId);
						return;
					}
					if (m_isFailed) return;

					if (!m_activeRequests.contains(chunkId) && !m_pendingChunks.contains(chunkId)) {
						dispatchChunk(chunkId);
					}
					});
			}
			else {	// 超过重试次数，标记为失败
				chunk.errorString = error;
				chunk.isEnded = true;
				if (!m_failedChunks.contains(chunkId))
					m_failedChunks.enqueue(chunkId);

				m_isFailed = true;
				// 把未开始的分片转移到失败队列，保证 pending 清空
				while (!m_pendingChunks.isEmpty()) {
					int id = m_pendingChunks.dequeue();
					if (!m_failedChunks.contains(id))
						m_failedChunks.enqueue(id);
				}
				checkCompletion();
			}
		}
	}
	// 检查是否有待下载的分片，如果有则继续调度
	if (!m_isPaused && !m_isFailed && !m_isEnded && !m_pendingChunks.isEmpty()) {
		while (!m_pendingChunks.isEmpty() && m_activeRequests.size() < m_chunkCount) {
			int nextId = m_pendingChunks.dequeue();
			if (!dispatchChunk(nextId)) {
				m_pendingChunks.prepend(nextId);
				break;
			}
		}
	}
}

void DownloadTask::checkCompletion()
{
	if (m_isFailed) {
		if (m_isEnded) return;
		if (m_activeRequests.isEmpty() && m_pendingChunks.isEmpty()) {
			m_isEnded = true;
			m_progressTimer->stop();
			m_dbSaveTimer->stop();
			updateStateToDatabase(static_cast<int>(TaskRepository::TaskState::Failed));
			emit downloadEnded(m_taskId, true, tr("下载失败"), m_savePath);
		}
		return;
	}

	if (m_successfulChunks.size() == m_chunks.size()) {
		if (m_isMerging) return;
		m_isMerging = true;
		m_progressTimer->stop();
		m_dbSaveTimer->stop();
		mergeChunksAsync();
	}
}

void DownloadTask::mergeChunksAsync()
{
	QtConcurrent::run([this]() {
		// 在后台线程阻塞等待写盘线程关闭所有分片文件，不阻塞 UI 主线程
		for (auto it = m_chunks.begin(); it != m_chunks.end(); ++it) {
			FileWriterPool::instance()->closeFileBlocking(it.value().tempFilePath);
		}

		QFile target(m_savePath);
		bool success = true;
		QString error;
		int badChunkId = -1;

		if (!target.open(QIODevice::WriteOnly)) {
			success = false;
			error = tr("无法创建目标文件: %1").arg(target.errorString());
		}
		else {
			for (int i = 0; i < m_chunks.size(); ++i) {
				auto it = m_chunks.find(i);
				if (it == m_chunks.end()) continue;

				QFile part(it.value().tempFilePath);
				if (!part.open(QIODevice::ReadOnly)) {
					success = false;
					error = tr("无法打开临时文件: %1").arg(it.value().tempFilePath);
					badChunkId = it.value().id;
					break;
				}

				if (it.value().endByte >= it.value().startByte) {
					qint64 expected = it.value().endByte - it.value().startByte + 1;
					if (part.size() != expected) {
						success = false;
						error = tr("分片 %1 大小不匹配：期望 %2，实际 %3")
							.arg(it.value().id)
							.arg(expected)
							.arg(part.size());
						badChunkId = it.value().id;
						part.close();
						break;
					}
				}

				while (!part.atEnd()) {
					QByteArray data = part.read(64 * 1024);
					if (target.write(data) != data.size()) {
						success = false;
						error = tr("写入目标文件失败");
						break;
					}
				}
				part.close();
				if (!success) break;
			}
			target.close();

			if (success && m_totalSize > 0) {
				QFile check(m_savePath);
				if (!check.open(QIODevice::ReadOnly)) {
					success = false;
					error = tr("无法打开合并后的文件进行校验");
				}
				else {
					qint64 actual = check.size();
					check.close();
					if (actual != m_totalSize) {
						success = false;
						error = tr("合并后大小不匹配：期望 %1，实际 %2")
							.arg(m_totalSize).arg(actual);
					}
				}
			}
		}

		QMetaObject::invokeMethod(this, "mergeFinished", Qt::QueuedConnection,
			Q_ARG(bool, success), Q_ARG(QString, error), Q_ARG(int, badChunkId));
		});
}

void DownloadTask::mergeFinished(bool success, const QString& error, int badChunkId)
{
	m_isMerging = false;
	m_isEnded = true;

	bool errorOccurred = false;
	QString errorString;

	if (success) {
		updateStateToDatabase(static_cast<int>(TaskRepository::TaskState::Completed));
		cleanupTempFiles();
	}
	else {
		m_isFailed = true;
		errorOccurred = true;
		errorString = error;

		if (QFile::exists(m_savePath)) {
			QFile::remove(m_savePath);
		}

		// 如果明确是某个分片损坏/大小不对，重置该分片，让 retry 重新下载它
		if (badChunkId >= 0) {
			auto it = m_chunks.find(badChunkId);
			if (it != m_chunks.end()) {
				QFile::remove(it.value().tempFilePath); // 删掉坏分片
				it.value().isEnded = false;
				it.value().isSuccessful = false;
				it.value().downloaded = 0;
				it.value().retryCount = 0;
				it.value().errorString.clear();
				m_chunkDownloaded[badChunkId] = 0;
			}
			m_successfulChunks.removeAll(badChunkId);
			if (!m_failedChunks.contains(badChunkId)) {
				m_failedChunks.enqueue(badChunkId);
			}
		}

		updateStateToDatabase(static_cast<int>(TaskRepository::TaskState::Failed));
	}

	emit downloadEnded(m_taskId, errorOccurred, errorString, m_savePath);
}

void DownloadTask::pause()
{
	if (m_isPaused || m_isEnded) return;
	m_isPaused = true;
	for (auto req : m_activeRequests) {
		if (req) QMetaObject::invokeMethod(req, "doAbort", Qt::QueuedConnection);
	}
	m_progressTimer->stop();
	m_dbSaveTimer->stop();
	updateStateToDatabase(static_cast<int>(TaskRepository::TaskState::Paused));
	emit buttonUpdate(m_taskId, "pause");	// 通知外部下载任务已暂停
}

void DownloadTask::resume()
{
	if (!m_isPaused || m_isEnded) return;
	m_isPaused = false;
	updateStateToDatabase(static_cast<int>(TaskRepository::TaskState::Downloading));

	while (!m_failedChunks.isEmpty()) {
		int chunkId = m_failedChunks.dequeue();
		auto it = m_chunks.find(chunkId);
		if (it == m_chunks.end()) continue;
		ChunkInfo& chunk = it.value();
		chunk.isEnded = false;
		chunk.errorString.clear();
		m_pendingChunks.enqueue(chunkId);
	}

	m_progressTimer->start();
	m_dbSaveTimer->start();

	// 循环调度分片下载
	while (!m_pendingChunks.isEmpty() && m_activeRequests.size() < m_chunkCount) {
		int chunkId = m_pendingChunks.dequeue();
		if (!dispatchChunk(chunkId)) {
			m_pendingChunks.prepend(chunkId); // 放回队头，等信号量释放后再调度
			break;
		}
	}
	emit buttonUpdate(m_taskId, "resume");
}

void DownloadTask::cancel()
{
	if (m_isEnded) return;
	m_isPaused = false;
	m_isFailed = true;
	m_isEnded = true;
	for (auto req : m_activeRequests) {
		if (req) QMetaObject::invokeMethod(req, "doAbort", Qt::QueuedConnection);
	}
	m_progressTimer->stop();
	m_dbSaveTimer->stop();
	updateStateToDatabase(static_cast<int>(TaskRepository::TaskState::Failed));
	emit buttonUpdate(m_taskId, "cancel");
}

void DownloadTask::retry()
{
	if (!m_isFailed || !m_isEnded) return;

	m_isPaused = false;
	m_isFailed = false;
	m_isEnded = false;
	m_isMerging = false;

	while (!m_failedChunks.isEmpty()) {
		int chunkId = m_failedChunks.dequeue();
		auto it = m_chunks.find(chunkId);
		if (it != m_chunks.end()) {
			it.value().errorString.clear();
			it.value().retryCount = 0;
			it.value().isEnded = false;
			it.value().isSuccessful = false;
			m_pendingChunks.enqueue(chunkId);
		}
	}

	updateStateToDatabase(static_cast<int>(TaskRepository::TaskState::Downloading));
	m_progressTimer->start();
	m_dbSaveTimer->start();

	while (!m_pendingChunks.isEmpty() && m_activeRequests.size() < m_chunkCount) {
		int chunkId = m_pendingChunks.dequeue();
		if (!dispatchChunk(chunkId)) {
			m_pendingChunks.prepend(chunkId); // 放回队头，等信号量释放后再调度
			break;
		}
	}

	emit buttonUpdate(m_taskId, "retry");
	checkCompletion();
}

void DownloadTask::updateStateToDatabase(int state)
{
	QJsonArray chunksArray;
	for (auto it = m_chunks.begin(); it != m_chunks.end(); ++it) {
		QJsonObject obj;
		obj["id"] = it->id;
		obj["startByte"] = it->startByte;
		obj["endByte"] = it->endByte;
		obj["isEnded"] = it->isEnded;
		obj["isSuccessful"] = it->isSuccessful;
		obj["retryCount"] = it->retryCount;
		obj["downloaded"] = m_chunkDownloaded.value(it.key(), 0);
		obj["tempFilePath"] = it->tempFilePath;
		obj["errorString"] = it->errorString;
		chunksArray.append(obj);
	}
	QJsonDocument doc(chunksArray);
	TaskRepository repo;
	repo.updateDatabase(m_taskId, state, totalDownloaded(), doc.toJson(QJsonDocument::Compact));
}

void DownloadTask::cleanupTempFiles()
{
	if (!m_tempDir.isEmpty() && QDir(m_tempDir).exists()) {
		QDir(m_tempDir).removeRecursively();
	}
}

qint64 DownloadTask::totalDownloaded() const
{
	qint64 total = 0;
	for (auto it = m_chunkDownloaded.constBegin(); it != m_chunkDownloaded.constEnd(); ++it) {
		total += it.value();
	}
	return total;
}

void DownloadTask::restoreChunks(const QString& json)
{
	if (json.isEmpty()) return;

	// 1. 确保临时目录存在
	if (m_tempDir.isEmpty()) {
		initTempDir();
	}
	else if (!QDir(m_tempDir).exists()) {
		QDir().mkpath(m_tempDir);
	}

	QJsonDocument doc = QJsonDocument::fromJson(json.toUtf8());
	if (!doc.isArray()) return;
	QJsonArray array = doc.array();

	m_chunks.clear();
	m_pendingChunks.clear();
	m_successfulChunks.clear();
	m_failedChunks.clear();
	m_chunkDownloaded.clear();
	m_chunkBaseDownloaded.clear();

	for (const QJsonValue& val : array) {
		QJsonObject obj = val.toObject();
		ChunkInfo info;
		info.id = obj["id"].toInt();
		info.startByte = obj["startByte"].toVariant().toLongLong();
		info.endByte = obj["endByte"].toVariant().toLongLong();
		info.tempFilePath = obj["tempFilePath"].toString();
		info.errorString = obj["errorString"].toString();
		info.isEnded = obj["isEnded"].toBool();
		info.isSuccessful = obj["isSuccessful"].toBool();
		info.retryCount = obj["retryCount"].toInt();
		info.downloaded = obj["downloaded"].toVariant().toLongLong();

		// 2. 校验临时文件
		QFileInfo fileInfo(info.tempFilePath);
		const bool fileExists = fileInfo.exists();
		const qint64 fileSize = fileExists ? fileInfo.size() : 0;

		if (info.isSuccessful) {
			if (!fileExists) {
				// 已完成但文件丢失：重置为待下载，重新下载该分片
				qWarning() << "[DownloadTask] 已完成分片文件丢失，重置:"
					<< "chunkId=" << info.id
					<< "path=" << info.tempFilePath;
				info.isSuccessful = false;
				info.isEnded = false;
				info.downloaded = 0;
				info.retryCount = 0;
			}
		}
		else if (!info.isEnded) {
			// 未完成分片：以磁盘实际大小为准
			if (fileExists && fileSize > 0) {
				info.downloaded = fileSize;
			}
			else {
				info.downloaded = 0;
			}
		}
		// info.isEnded && !info.isSuccessful 是已失败分片，保留原状态等 retry

		m_chunks.insert(info.id, info);
		m_chunkDownloaded[info.id] = info.downloaded;

		if (info.isEnded) {
			if (info.isSuccessful) {
				m_successfulChunks.enqueue(info.id);
			}
			else {
				m_failedChunks.enqueue(info.id);
			}
		}
		else {
			m_pendingChunks.enqueue(info.id);
		}
	}
}

void DownloadTask::setRestoreInfo(const QString& tempFileDir, const QString& savePath,
	qint64 totalSize, bool supportsRange, int chunkCount)
{
	m_tempDir = tempFileDir;
	m_savePath = savePath;
	m_totalSize = totalSize;
	m_supportsRange = supportsRange;
	m_chunkCount = chunkCount > 0 ? chunkCount : 1;
}

void DownloadTask::markAsPaused()
{
	m_isPaused = true;
}

void DownloadTask::markAsFailed()
{
	m_isFailed = true;
	m_isEnded = true;
}

