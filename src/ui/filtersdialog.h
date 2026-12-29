#pragma once
#include <QDialog>
#include <obs.h>

class QListWidget;
class QVBoxLayout;
class QLabel;
class QWidget;

// "Filtres" like OBS: the list of filters of one source or one scene, in
// order (the first is applied first), each with an eye to switch it off,
// up / down, remove, and its own settings drawn from its libobs properties.
// "+" offers every video filter (or audio filter) libobs has on this machine,
// named in plain French.
class FiltersDialog : public QDialog {
	Q_OBJECT
public:
	FiltersDialog(obs_source_t *source, QWidget *parent = nullptr);
	~FiltersDialog() override;
	// Filters of this source, first applied first.
	static QVector<obs_source_t *> filtersOf(obs_source_t *source); // not referenced
	// Plain name of a filter type ("chroma_key_filter_v2" → "Fond vert (incrustation)").
	static QString filterLabel(const char *id);

private:
	void refresh();
	void showProps(obs_source_t *filter);
	void addMenu();
	obs_source_t *current() const;

	obs_source_t *m_source;
	QListWidget *m_list = nullptr;
	QVBoxLayout *m_propsLayout = nullptr;
	QWidget *m_props = nullptr;
	QLabel *m_propsTitle = nullptr;
};

// Generic form for libobs properties (bool, number, text, list, colour, path,
// font, button), applied to the source at once.
QWidget *propertiesForm(obs_source_t *src, QWidget *parent = nullptr);
