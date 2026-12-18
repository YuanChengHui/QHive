#pragma once

#include <QString>
#include <QMetaType>

/**
 * 任务状态枚举
 * 与 TaskRepository::TaskState 保持数值一致，方便直接转换
 */
enum class TaskState {
	Waiting = 0,
	Downloading = 1,
	Paused = 2,
	Completed = 3,
	Failed = 4
};

/**
 * 单个分片的信息
 * id: 分片 ID，从 0 开始
 * startByte: 分片起始字节（闭区间）
 * endByte: 分片结束字节（闭区间）
 * tempFilePath: 临时文件路径
 * errorString: 失败原因
 * isEnded: 是否结束（成功或最终失败）
 * isSuccessful: 是否成功
 * retryCount: 已重试次数,超过 3 次则认为最终失败
 * downloaded: 已下载字节数（用于断点续传）
 */
struct ChunkInfo {
	int     id = 0;
	qint64  startByte = 0;
	qint64  endByte = 0;
	QString tempFilePath;
	QString errorString;
	bool    isEnded = false;
	bool    isSuccessful = false;
	int     retryCount = 0;
	qint64  downloaded = 0;
};

// 让 ChunkInfo 可以跨线程通过信号槽传递
Q_DECLARE_METATYPE(ChunkInfo)