/// @file takt.hpp
/// @brief Umbrella header of takt: includes takt-base (base.hpp) and every header of the
/// application patterns.

#ifndef TAKT_TAKT_HPP
#define TAKT_TAKT_HPP

#include "takt/app/unit.hpp"
#include "takt/app/unit_manager.hpp"
#include "takt/base.hpp"
#include "takt/cli/command_line.hpp"
#include "takt/event/signal.hpp"
#include "takt/functional/inplace_function.hpp"
#include "takt/object/object_type.hpp"
#include "takt/object/object_type_registry.hpp"
#include "takt/state/state_machine.hpp"
#include "takt/task/active_object.hpp"
#include "takt/task/task.hpp"
#include "takt/task/task_executor.hpp"
#include "takt/task/task_scheduler.hpp"

#endif  // TAKT_TAKT_HPP
