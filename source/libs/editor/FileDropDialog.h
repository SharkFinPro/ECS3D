#ifndef FILEDROPDIALOG_H
#define FILEDROPDIALOG_H

#include "DropFlow.h"
#include <string>
#include <vector>

// The "Dropped Files" modal over DropFlow.
class FileDropDialog {
public:
  explicit FileDropDialog(DropFlow::Actions actions);

  // Called every frame with what was dropped since the last one, hidden GUI or not.
  void display(const std::vector<std::string>& droppedPaths, bool editable);

private:
  DropFlow m_flow;

  void displayFiles() const;

  void displayButtons(bool editable);
};

#endif //FILEDROPDIALOG_H
