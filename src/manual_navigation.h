#pragma once
namespace manualNavigation {
inline int next(int group, int count, int direction) {
  if (count <= 1 || !direction) return count > 0 ? ((group % count) + count) % count : 0;
  group = ((group % count) + count) % count;
  return (group + (direction < 0 ? count - 1 : 1)) % count;
}
inline bool hit(int x, int y, int left, int top, int width, int height) {
  return left >= 0 && top >= 0 && x >= left && x < left + width && y >= top && y < top + height;
}
}
