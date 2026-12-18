#include "DatabaseManager.h"

#include <QDir>
#include <QDebug>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>

DatabaseManager::DatabaseManager(QObject* parent)
	: QObject(parent)
{
}

DatabaseManager* DatabaseManager::instance()
{
	static DatabaseManager* inst = new DatabaseManager;
	return inst;
}

bool DatabaseManager::init(const QString& dbPath)
{
	QString path = dbPath;
	if (path.isEmpty()) {
		QString appDataDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
		QDir dir(appDataDir);
		if (!dir.exists()) dir.mkpath(".");
		path = dir.filePath("downloads.db");
	}

	m_db = QSqlDatabase::addDatabase("QSQLITE");
	m_db.setDatabaseName(path);

	if (!m_db.open()) {
		qCritical() << "数据库打开失败：" << m_db.lastError().text();
		return false;
	}

	// SQLite 性能调优
	QSqlQuery pragma(m_db);
	pragma.exec("PRAGMA journal_mode = WAL;");      // 写前日志，读写不互斥
	pragma.exec("PRAGMA synchronous = NORMAL;");    // 降低 fsync 频率，写性能提升 5~10 倍
	pragma.exec("PRAGMA temp_store = MEMORY;");     // 临时表放内存
	pragma.exec("PRAGMA cache_size = -8000;");      // 8MB 页缓存

	QSqlQuery query(m_db);
	if (!query.exec(R"(
    CREATE TABLE IF NOT EXISTS tasks (
		task_id          TEXT PRIMARY KEY,  
	    state            INTEGER DEFAULT 0,
        url              TEXT NOT NULL,
        file_name        TEXT,
        save_path        TEXT,
        temp_file_dir    TEXT,
        total_size       INTEGER DEFAULT -1,
        downloaded_bytes INTEGER DEFAULT 0,
        supports_range   INTEGER DEFAULT 1,
        chunk_count      INTEGER DEFAULT 1,
        chunks           TEXT,
        created_time     INTEGER,
        updated_time     INTEGER
    )
)")) {
		qCritical() << "创建表失败：" << query.lastError().text();
		return false;
	}
	qDebug() << "数据库初始化成功，路径：" << path;
	return true;
}

QSqlDatabase DatabaseManager::database() const
{
	return m_db;
}

void DatabaseManager::close()
{
	if (m_db.isOpen()) m_db.close();
}