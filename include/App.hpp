#pragma once
#include <gtkmm/application.h>
#include <memory>

// App -- the Gtk::Application. Thin: stands up logging in create(), builds the
// Shell on activate. (CANON: thin bootstrap -- main -> App::create() -> Shell.)
namespace quire {

class Shell;

class App : public Gtk::Application {
public:
    static Glib::RefPtr<App> create();

protected:
    App();
    void on_activate() override;
    void on_startup() override;   // accelerators, driven from core::shortcut_registry()
    // `quire file.pdf` / `quire ~/books/foo` (s008). Raised at s005, again at
    // s006, and both times from the same side: nothing in this app could open a
    // document without a human operating a file chooser, so no surface built on
    // top of an open document could be smoke-tested from a script or reached
    // with one command. HANDLES_OPEN is the flag that makes GTK route argv here
    // instead of discarding it and calling on_activate.
    void on_open(const type_vec_files& files, const Glib::ustring& hint) override;

private:
    Shell* ensure_shell();      // build-and-present on first call; the window after
    Shell* m_shell = nullptr;   // owned by the application via add_window
};

}  // namespace quire
