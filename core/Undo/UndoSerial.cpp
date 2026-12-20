#include "Undo/UndoSerial.h"

#include <atomic>

namespace raf3d::undo {

quint64 nextUndoSerial()
{
    static std::atomic<quint64> serial{0};
    return ++serial;
}

} // namespace raf3d::undo
