#pragma once
#include "TrainingPlot.h"
#include <QJsonObject>
#include <QSplitter>

namespace NMSDK::structural::ui
{
QJsonObject encodeDataset(const PatternDataset& data);
struct DatasetImport
{
    bool explicitSplit=false;
    double secondsPerUnit=1.;
};
PatternDataset decodeDataset(const QByteArray& buffer, double secondsPerUnit=1., bool features=false,
                             DatasetImport* info=nullptr, double sourceTick=0);
bool previewPatternImport(QWidget* parent,const QByteArray& bytes,double scale,PatternDataset& current);
bool previewFeatureEncoding(QWidget* parent,const PatternDataset& current,PatternDataset& data,bool autoSplit);
QString spikePrototypeHint();
void requireSpikePrototypes(const PatternDataset& data);
QByteArray tabular(const PatternDataset& data, double secondsPerUnit=1., QChar separator='\t');
QByteArray readFile(const QString& path);
void writeFile(const QString& path,const QByteArray& data);

class PatternDatasetWidget : public QWidget
{
    Q_OBJECT
public:
    explicit PatternDatasetWidget(QWidget* parent=nullptr);
    void replace(const PatternDataset& data, bool undoable=true);
    const PatternDataset& data() const { return dataset; }
    void setStep(double seconds);
    void setDirectory(const QString& path) { directory=path; }
    void setProjectDirectory(const QString& path) { projectDirectory=path; }
    std::vector<int> selection() const;
    void selectRows(const std::vector<int>& rows);
    void openFile(const QString& path, bool raw=false);
    void editRow(int index);
    void setReadOnly(bool ro);
signals:
    void changed();
    void picked();
private:
    PatternDataset dataset;
    std::vector<PatternDataset> undo;
    QTableWidget* table;
    TrainingPlot* raster;
    QComboBox* units;
    QLabel* status;
    QComboBox *spikeRow,*spikeInput;
    QLineEdit* delay;
    QPushButton* applyDelay;
    bool readOnly=false;
    void syncSpike();
    void changeSpike(int input,double value);
    bool detach(const SpikePattern&);
    bool eventFilter(QObject*,QEvent*) override;
    QString directory,projectDirectory;
    double step=.0005;
    double scale() const;
    std::string uniqueId(QString prefix) const;
    void display(int row);
    void preview();
    void act(const std::function<void()>& fn);
    void editFeatures(PatternDataset data,bool autoSplit=false);
    void editSplit();
    void clipboardPaste();
    void copy();
    void mutate(const std::function<void(PatternDataset&)>& fn);
};
}
