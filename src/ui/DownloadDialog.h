#pragma once

#include "ui_DownloadDialog.h" 

#include <QUrl>
#include <QDialog>
#include <QClipboard>


class DownloadDialog : public QDialog
{
	Q_OBJECT

public:
	explicit DownloadDialog(QWidget* parent = nullptr);
	~DownloadDialog() override;

signals:
	void startDownload(const QString& taskId, const QUrl& url, const QString& initialFilename, const QString& saveDir);

private slots:
	void on_downloadButton_clicked();
	void on_cancelDownload_clicked();
	void on_changeSavePathButton_clicked();

protected:
	bool eventFilter(QObject* watched, QEvent* event) override;

private:
	void getFileNameFromUrl();	// 从 URL 中获取文件名
	void populateUrlFromClipboard();	// 从剪贴板中获取 URL

private:
	Ui::DownloadDialogClass ui;

	QClipboard* clipboard;
};
