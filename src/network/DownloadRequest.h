#pragma once

#include "NetworkRequest.h"

#include <QNetworkReply>
#include <QUrl>
#include <QString>

class DownloadRequest : public NetworkRequest
{
	Q_OBJECT
public:
	DownloadRequest(const QUrl& url, qint64 startByte, qint64 endByte,
		const QString& tempFilePath, int chunkId, const QString& taskId,
		QObject* parent = nullptr);
	~DownloadRequest() override;

	void start(QNetworkAccessManager* nam) override;

	int chunkId() const { return m_chunkId; }
	QString taskId() const { return m_taskId; }

signals:
	void dataProgressUpdate(int chunkId, const QByteArray& data, qint64 received);
	void finished(int chunkId, bool success, const QString& error);	// 分片下载完成信号

public slots:
	void doAbort();

private slots:
	void onReadyRead();
	void onFinished();
	//void onErrorOccurred(QNetworkReply::NetworkError code);

private:
	QUrl m_url;
	qint64 m_startByte;
	qint64 m_endByte;
	QString m_tempFilePath;
	int m_chunkId;
	QString m_taskId;

	QNetworkAccessManager* m_nam = nullptr;
	QNetworkReply* m_reply = nullptr;
	qint64 m_receivedBytes = 0;	// 已接收字节数
	bool m_aborted = false;	// 请求是否被取消/暂停
	bool m_released = false;
};