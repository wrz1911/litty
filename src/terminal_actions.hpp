#pragma once

#include <libliui/agency/agency.h>

namespace litty {

// World action names of the terminal node, in the same order as
// kTerminalActionDetails.
inline constexpr const char *kTerminalActions[] = {"scroll",
                                                   "set_text_selection"};

// Per-action self-description so an agent that has never seen litty can learn
// the custom action arguments straight from observe.snapshot.
inline constexpr libliui_agency_action_desc kTerminalActionDetails[] = {
    {.struct_size = sizeof(libliui_agency_action_desc),
     .name = "scroll",
     .description =
         "Scroll the terminal viewport. Direct forms: delta (lines, negative "
         "up), row (absolute scrollback row, 0 = top) or to (top|bottom). "
         "AT-SPI text actions send type/start/end/to_point/x/y instead.",
     .arguments_json =
         R"json({
           "type": "object",
           "properties": {
             "delta": {"type": "integer", "minimum": -1000000,
                       "maximum": 1000000,
                       "description": "Scroll by lines; negative reveals older output, positive reveals newer lines"},
             "row": {"type": "integer", "minimum": 0,
                     "description": "Jump so this absolute scrollback row is the first visible row"},
             "to": {"type": "string", "enum": ["top", "bottom"],
                    "description": "Jump to the top of the scrollback or back to the active area"},
             "type": {"type": "integer",
                      "description": "AT-SPI scroll type (0/2 start line to top, 1/3 end line to bottom, 4/5 page, 6 only when out of view)"},
             "start": {"type": "integer", "minimum": 0,
                       "description": "UTF-8 byte offset of the AT-SPI range start"},
             "end": {"type": "integer", "minimum": 0,
                     "description": "UTF-8 byte offset of the AT-SPI range end"},
             "to_point": {"type": "boolean",
                          "description": "With type 6, scroll only when the point is outside the viewport"},
             "x": {"type": "number", "description": "Window x of the AT-SPI point"},
             "y": {"type": "number", "description": "Window y of the AT-SPI point"}
           }
         })json",
     .example_json = R"json({"delta":-5})json"},
    {.struct_size = sizeof(libliui_agency_action_desc),
     .name = "set_text_selection",
     .description =
         "Select a visible text range of the terminal. caret and anchor are "
         "UTF-8 byte offsets into the published value; equal offsets clear "
         "the selection.",
     .arguments_json =
         R"json({
           "type": "object",
           "properties": {
             "caret": {"type": "integer", "minimum": 0,
                       "description": "UTF-8 byte offset of the selection end (the caret)"},
             "anchor": {"type": "integer", "minimum": 0,
                        "description": "UTF-8 byte offset of the selection start; equal to caret clears the selection"}
           },
           "required": ["caret", "anchor"]
         })json",
     .example_json = R"json({"caret":10,"anchor":0})json"},
};

} // namespace litty
