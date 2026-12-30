#ifndef ASSETGRIDROWS_H
#define ASSETGRIDROWS_H

// The rows of the Assets panel's grid to draw, first to last; last is below first when none is.
struct AssetGridRows {
  int first = 0;
  int last = -1;

  [[nodiscard]] bool contains(const int row) const { return row >= first && row <= last; }
};

// The rows whose tiles overlap the clip rectangle's top to bottom; touching an edge is not overlapping, as for
// ImGui::IsRectVisible. Row n spans gridTop + n * rowPitch to cellHeight below that.
[[nodiscard]] inline AssetGridRows assetGridRowsInView(const int itemCount, const int columns, const float rowPitch,
                                                       const float cellHeight, const float gridTop,
                                                       const float clipTop, const float clipBottom)
{
  AssetGridRows inView;
  const int rowCount = columns > 0 ? (itemCount + columns - 1) / columns : 0;

  for (int row = 0; row < rowCount; ++row)
  {
    const float top = gridTop + static_cast<float>(row) * rowPitch;

    // Rows only go down from here.
    if (top >= clipBottom)
    {
      break;
    }

    if (top + cellHeight > clipTop)
    {
      if (inView.last < inView.first)
      {
        inView.first = row;
      }

      inView.last = row;
    }
  }

  return inView;
}

#endif //ASSETGRIDROWS_H
