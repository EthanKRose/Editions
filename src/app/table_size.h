#pragma once

#include <QDialog>
#include <QWidget>

#include <cstddef>

class QSpinBox;

namespace de {

// Squares to choose the size of a new table with: by moving the mouse over them and a click, or by the arrow
// keys and Enter.
class TableSizeGrid : public QWidget {
    Q_OBJECT

public:
    static constexpr int mostRows = 8, mostColumns = 10;

    explicit TableSizeGrid(QWidget* parent = nullptr);
    void reset(); // to one cell
    QSize sizeHint() const override;

Q_SIGNALS:
    void chosen(std::size_t rows, std::size_t columns);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;

private:
    void choose(int rows, int columns); // within the limits
    void chooseAt(QPointF place);

    int rows_ = 1, columns_ = 1;
};

// Asks for any size that a new table can have.
class InsertTableDialog : public QDialog {
    Q_OBJECT

public:
    explicit InsertTableDialog(QWidget* parent);
    std::size_t rows() const;
    std::size_t columns() const;

private:
    QSpinBox *columns_, *rows_;
};

} // namespace de
