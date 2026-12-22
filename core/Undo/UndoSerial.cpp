#include "Undo/UndoSerial.h"

#include <atomic>

namespace spatialae::undo {

quint64 nextUndoSerial()
{
    static std::atomic<quint64> serial{0};
    return ++serial;
}

} // namespace spatialae::undo
