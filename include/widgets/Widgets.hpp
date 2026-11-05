#pragma once
#include "widgets/Named.hpp"

#include <gtkmm/box.h>
#include <gtkmm/checkbutton.h>
#include <gtkmm/button.h>
#include <gtkmm/drawingarea.h>
#include <gtkmm/dropdown.h>
#include <gtkmm/entry.h>
#include <gtkmm/expander.h>
#include <gtkmm/image.h>
#include <gtkmm/label.h>
#include <gtkmm/listbox.h>
#include <gtkmm/menubutton.h>
#include <gtkmm/scrolledwindow.h>
#include <gtkmm/spinbutton.h>
#include <gtkmm/stack.h>
#include <gtkmm/stacksidebar.h>
#include <gtkmm/togglebutton.h>

// The wrapper aliases. Widen on demand, not for symmetry (CANON). Each line is
// the whole cost of making a GTK widget name-mandatory in Quire's app code.
namespace quire::widgets {

using Box            = Named<Gtk::Box>;
using CheckButton    = Named<Gtk::CheckButton>;   // s010 3b
using Button         = Named<Gtk::Button>;
// s003. DrawingArea and Label arrive unregistered in the thumbnail strip (one
// pair per page); DropDown and SpinButton are the plan page's two inputs.
using DrawingArea    = Named<Gtk::DrawingArea>;
using DropDown       = Named<Gtk::DropDown>;
using SpinButton     = Named<Gtk::SpinButton>;
using Image          = Named<Gtk::Image>;
using Label          = Named<Gtk::Label>;
using ListBox        = Named<Gtk::ListBox>;
using MenuButton     = Named<Gtk::MenuButton>;
using ScrolledWindow = Named<Gtk::ScrolledWindow>;
using Stack          = Named<Gtk::Stack>;
using StackSidebar   = Named<Gtk::StackSidebar>;
// s009: the process sidebar (one Expander per step) and the view toggle.
using Expander       = Named<Gtk::Expander>;
using ToggleButton   = Named<Gtk::ToggleButton>;
using Entry          = Named<Gtk::Entry>;   // s009: the stock editor's text fields

}  // namespace quire::widgets
