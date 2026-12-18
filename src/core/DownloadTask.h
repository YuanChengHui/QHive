#pragma once

#include "DownloadTypes.h"

#include <QObject>
#include <QUrl>
#include <QMap>
#include <QQueue>
#include <QTimer>

class HeadRequest;
class DownloadRequest;

class DownloadTask : public QObject
{
	Q_OBJECT
public:
	DownloadTask(const QString& taskId, const QUrl& url,
		const QString& initialFileName, const QString& saveDir,
		QObject* parent = nullptr);

	~DownloadTask() override;
	void headRequest();
	void start();
	void pause();
	void resume();
	void cancel();
	void retry();

	// 恢复相关
	void restoreChunks(const QString& json);
	void setRestoreInfo(const QString& tempFileDir, const QString& savePath,
		qint64 totalSize, bool supportsRange, int chunkCount);
	void markAsPaused();
	void markAsFailed();

	QString taskId() const { return m_taskId; }

signals:
	void headRequestResult(bool result, const QString& errorString,
		const QString& taskId, const QUrl& url, const QString& fileName,
		const QString& fullSavePath, const QString& tempFileDir,
		qint64 totalSize, bool supportsRange, int chunkCount);
	void buttonUpdate(const QString& taskId, const QString& action);
	void progressUpdate(const QString& taskId, qint64 received);
	void downloadEnded(const QString& taskId, bool error,
		const QString& errorString, const QString& savePath);

private slots:
	void onChunkData(int chunkId, const QByteArray& data, qint64 received);
	void onChunkFinished(int chunkId, bool success, const QString& error);
	void mergeFinished(bool success, const QString& error, int badChunkId);

private:
	void initTempDir();
	void initTimer();
	void initChunks();	// 初始化分片信息

	QString parseFileName(const QByteArray& contentDisposition, const QByteArray& contentType);	// 解析文件名
	QString generateUniqueFileName();	// 生成唯一文件名
	bool checkDiskSpace(qint64 requiredBytes, QString& errorString);	// 检测磁盘空间
	bool dispatchChunk(int chunkId);	// 分片下载调度

	void checkCompletion();	// 检查下载是否完成
	void mergeChunksAsync();	// 异步合并分片

	void updateStateToDatabase(int state);	// 更新下载任务状态到数据库

	void cleanupTempFiles();	// 清理临时文件
	qint64 totalDownloaded() const;	// 计算总下载字节数

	QString m_taskId;
	QUrl m_url;
	QString m_savePath;	// 完整保存路径，包括文件名
	qint64 m_totalSize = -1;
	bool m_supportsRange = false;
	int m_chunkCount = 1;	// 分片数
	QString m_fileName;
	QString m_saveDir;	// 保存目录
	QString m_tempDir;	// 临时目录，用于存放分片文件

	QMap<int, ChunkInfo> m_chunks;	// 分片信息，key 为分片 ID
	QMap<int, DownloadRequest*> m_activeRequests;// 正在下载的分片请求，key 为分片 ID
	QQueue<int> m_pendingChunks;	// 待下载的分片队列
	QQueue<int> m_failedChunks;		// 下载失败的分片队列
	QQueue<int> m_successfulChunks;	// 下载成功的分片队列

	QMap<int, qint64> m_chunkDownloaded;	// 分片已下载的字节数，key 为分片 ID
	QMap<int, qint64> m_chunkBaseDownloaded;	// 分片已下载的基础字节数，key 为分片 ID

	bool m_isPaused = false;	// 是否暂停
	// 是否失败，针对整个任务而言，只要有一个分片失败，就认为整个任务失败，主要是手动取消和网络问题
	bool m_isFailed = false;
	bool m_isEnded = false;		// 任务是否结束
	bool m_isMerging = false;	// 是否正在合并

	QTimer* m_progressTimer = nullptr;	// 用于定时更新进度
	QTimer* m_dbSaveTimer = nullptr;	// 用于定时保存数据库
};