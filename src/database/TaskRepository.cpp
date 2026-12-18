#include "TaskRepository.h"
#include "DatabaseManager.h"

#include <QSqlQuery>
#include <QSqlError>
#include <QDateTime>
#include <QDebug>

bool TaskRepository::saveTask(const TaskInfo& task)
{
	QSqlDatabase db = DatabaseManager::instance()->database();
	if (!db.isOpen()) return false;

	QSqlQuery query(db);
	query.prepare(R"(
        INSERT INTO tasks 
        (task_id, state, url, file_name, save_path, temp_file_dir, total_size, downloaded_bytes,  
          supports_range, chunk_count, chunks, created_time, updated_time)
        VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)
		)");
	query.addBindValue(task.taskId);
	query.addBindValue(task.state);
	query.addBindValue(task.url);
	query.addBindValue(task.fileName);
	query.addBindValue(task.savePath);
	query.addBindValue(task.tempFileDir);
	query.addBindValue(task.totalSize);
	query.addBindValue(task.downloadedBytes);
	query.addBindValue(task.supportsRange ? 1 : 0);
	query.addBindValue(task.chunkCount);
	query.addBindValue(task.chunksJson);
	qint64 now = QDateTime::currentSecsSinceEpoch();
	query.addBindValue(now);
	query.addBindValue(now);

	if (!query.exec()) {
		qWarning() << "保存任务失败:" << query.lastError().text();
		return false;
	}
	return true;
}

bool TaskRepository::deleteTask(const QString& taskId)
{
	QSqlDatabase db = DatabaseManager::instance()->database();
	if (!db.isOpen()) return false;

	QSqlQuery query(db);
	query.prepare("DELETE FROM tasks WHERE task_id = ?");
	query.addBindValue(taskId);

	if (!query.exec()) {
		qWarning() << "删除任务失败:" << query.lastError().text();
		return false;
	}
	return true;
}

QList<TaskRepository::TaskInfo> TaskRepository::loadAllTasks()
{
	QList<TaskInfo> tasks;
	QSqlDatabase db = DatabaseManager::instance()->database();
	if (!db.isOpen()) return tasks;

	QSqlQuery query("SELECT * FROM tasks", db);
	while (query.next()) {
		TaskInfo info;
		info.taskId = query.value("task_id").toString();
		info.state = query.value("state").toInt();
		info.url = query.value("url").toString();
		info.fileName = query.value("file_name").toString();
		info.savePath = query.value("save_path").toString();
		info.tempFileDir = query.value("temp_file_dir").toString();
		info.totalSize = query.value("total_size").toLongLong();
		info.downloadedBytes = query.value("downloaded_bytes").toLongLong();
		info.supportsRange = query.value("supports_range").toInt() != 0;
		info.chunkCount = query.value("chunk_count").toInt();
		info.chunksJson = query.value("chunks").toString();
		info.createdTime = query.value("created_time").toLongLong();
		info.updatedTime = query.value("updated_time").toLongLong();
		tasks.append(info);
	}
	return tasks;
}

TaskRepository::TaskInfo TaskRepository::loadTask(const QString& taskId)
{
	TaskInfo info;
	QSqlDatabase db = DatabaseManager::instance()->database();
	if (!db.isOpen()) return info;

	QSqlQuery query(db);
	query.prepare("SELECT * FROM tasks WHERE task_id = ?");
	query.addBindValue(taskId);
	if (query.exec() && query.next()) {
		info.taskId = query.value("task_id").toString();
		info.state = query.value("state").toInt();
		info.url = query.value("url").toString();
		info.fileName = query.value("file_name").toString();
		info.savePath = query.value("save_path").toString();
		info.tempFileDir = query.value("temp_file_dir").toString();
		info.totalSize = query.value("total_size").toLongLong();
		info.downloadedBytes = query.value("downloaded_bytes").toLongLong();
		info.supportsRange = query.value("supports_range").toInt() != 0;
		info.chunkCount = query.value("chunk_count").toInt();
		info.chunksJson = query.value("chunks").toString();
		info.createdTime = query.value("created_time").toLongLong();
		info.updatedTime = query.value("updated_time").toLongLong();
	}
	return info;
}

bool TaskRepository::updateDatabase(const QString& taskId, int state,
	qint64 downloadedBytes, const QString& chunksJson)
{
	QSqlDatabase db = DatabaseManager::instance()->database();
	if (!db.isOpen()) return false;

	QSqlQuery query(db);
	query.prepare(R"(
        UPDATE tasks
        SET state = ?,
            downloaded_bytes = ?,
            chunks = ?,
            updated_time = ?
        WHERE task_id = ?
    )");
	query.addBindValue(state);
	query.addBindValue(downloadedBytes);
	query.addBindValue(chunksJson);
	query.addBindValue(QDateTime::currentSecsSinceEpoch());
	query.addBindValue(taskId);

	if (!query.exec()) {
		qWarning() << "[TaskRepository] 更新任务失败:"
			<< query.lastError().text()
			<< "taskId:" << taskId;
		return false;
	}
	return true;
}