#pragma once
#include <QDateTime>
#include <QImage>
#include <QObject>
#include <QString>
#include <QVector>

// One "moment fort": the seconds before the ★ was pressed, saved as clips
// ready to post.
struct Moment {
	QString title;
	QDateTime when;
	QString path;  // 16:9 MP4 (empty until the file is written)
	QString vpath; // 9:16 MP4, when the vertical picture was on
	QString thumb; // picture of the program at the moment of the ★
	int seconds = 30;
	bool automatic = false; // found by the applause detector, not by a ★
	// What was said during the clip (live subtitles), in ms of the clip.
	struct Line {
		qint64 a = 0, b = 0;
		QString text;
	};
	QVector<Line> lines;
	qint64 sessionFrom = -1, sessionTo = -1; // span of the clip in régie time (to collect the lines)
};

// The list of clips made during lives and recordings, newest first.
class Moments : public QObject {
	Q_OBJECT
public:
	explicit Moments(QObject *parent = nullptr) : QObject(parent) {}

	const QVector<Moment> &list() const { return m_list; }
	// A ★ was pressed: a new entry waits for its files.
	void begin(const QImage &thumb, const QString &folder, int seconds, bool automatic = false);
	void setSpan(int i, qint64 from, qint64 to);
	void setLines(int i, const QVector<Moment::Line> &lines);
	// A clip file was written (by the 16:9 or 9:16 memory).
	void fileSaved(const QString &path, bool vertical);
	void setTitle(int i, const QString &title);
	void remove(int i); // from the list only, the files stay on disk

	bool save(const QString &path) const;
	bool load(const QString &path);

signals:
	void changed();

private:
	QVector<Moment> m_list;
};
