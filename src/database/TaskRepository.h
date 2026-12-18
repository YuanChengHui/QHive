#pragma once

#include <QString>
#include <QList>

class TaskRepository
{
public:
	// 任务状态枚举	
	enum class TaskState {
		Waiting = 0,
		Downloading = 1,
		Paused = 2,
		Completed = 3,
		Failed = 4
	};
	// 任务信息结构体
	struct TaskInfo {
		QString taskId;	// 任务唯一标识
		int state = 0;// 任务状态
		QString url;	// 下载链接
		QString fileName;// 文件名
		QString savePath;// 保存路径
		QString tempFileDir;// 临时文件目录
		qint64 totalSize = -1;// 总大小
		qint64 downloadedBytes = 0;// 已下载字节数
		bool supportsRange = true;// 是否支持范围请求
		int chunkCount = 1;// 分片数
		QString chunksJson;// 分片信息JSON
		qint64 createdTime = 0;// 创建时间
		qint64 updatedTime = 0;// 更新时间	
	};

	TaskRepository() = default;

	bool saveTask(const TaskInfo& task);
	bool deleteTask(const QString& taskId);
	QList<TaskInfo> loadAllTasks();
	TaskInfo loadTask(const QString& taskId);
	bool updateDatabase(const QString& taskId, int state,
		qint64 downloadedBytes, const QString& chunksJson);
};