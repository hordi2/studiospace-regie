#pragma once
#include <obs.h>
#include <QDialog>

// Picture settings of one input, applied live as libobs filters (saved with the
// source): light, colour, colour wheels, mask, LUT, green screen and cropping.
class SourceTuneDialog : public QDialog {
	Q_OBJECT
public:
	explicit SourceTuneDialog(obs_source_t *source, QWidget *parent = nullptr);
	~SourceTuneDialog() override;

	// Filters made by this dialog, by role (also used by tests).
	static obs_source_t *filter(obs_source_t *src, const char *role, bool create);
	static void removeFilter(obs_source_t *src, const char *role);
	static void setGreenScreen(obs_source_t *src, bool on, const QString &color = "green", int similarity = 400,
				   int smoothness = 80, int spill = 100);

private:
	obs_source_t *m_source;
	obs_data_t *m_gradeSettings = nullptr;
};
