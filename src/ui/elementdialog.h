#pragma once
#include <QDialog>
#include <obs.h>

class QLabel;
class QTimer;
class QFormLayout;

// Creates or edits a scene element (clock, countdown, stopwatch, shape,
// gradient, QR code, ticker, audio visualiser) with a live preview.
class ElementDialog : public QDialog {
	Q_OBJECT
public:
	// settings: the element's settings (edited in place, the caller keeps its reference).
	ElementDialog(obs_data_t *settings, bool isNew, QWidget *parent = nullptr);
	~ElementDialog() override;
	// New element of this kind, after asking for its settings. nullptr if cancelled.
	static obs_source_t *create(const QString &kind, QWidget *parent);
	// Edits an existing element (applies on OK).
	static bool edit(obs_source_t *src, QWidget *parent);

private:
	void build();
	void redraw();

	obs_data_t *m_s;
	QLabel *m_preview = nullptr;
	QTimer *m_timer = nullptr;
	QFormLayout *m_form = nullptr;
	double m_t = 0;
};
