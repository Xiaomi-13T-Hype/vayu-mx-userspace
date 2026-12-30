#!/usr/bin/env python3
import subprocess
import threading
import tkinter as tk
from tkinter import ttk, messagebox

CTL = "/usr/local/libexec/vayu-fp-ctl"

HINTS = {
    1025: "Повтор участка — немного сдвиньте палец",
    1026: "Датчик загрязнён или слишком влажный",
    1028: "Неполное касание — приложите палец плотнее",
    1029: "Слишком быстро — задержите палец на секунду",
}

class FingerprintApp:
    def __init__(self, root):
        self.root = root
        self.root.title("Отпечаток пальца")
        self.root.geometry("420x520")
        self.root.configure(bg="#1b1e20")
        self.proc = None

        style = ttk.Style()
        style.theme_use("clam")
        style.configure("TProgressbar", thickness=20, troughcolor="#31363b", background="#3daee9")

        tk.Label(root, text="Отпечаток пальца", font=("Noto Sans", 20, "bold"),
                 fg="#eff0f1", bg="#1b1e20").pack(pady=(24, 6))
        tk.Label(root, text="Poco X3 Pro (Goodix GF_CHIP_3626ZS1)", font=("Noto Sans", 10),
                 fg="#a1a9b1", bg="#1b1e20").pack(pady=(0, 18))

        self.status_var = tk.StringVar(value="Проверка...")
        self.status_lbl = tk.Label(root, textvariable=self.status_var, font=("Noto Sans", 12, "bold"),
                                   fg="#3daee9", bg="#232629", padx=16, pady=12, wraplength=360)
        self.status_lbl.pack(fill="x", padx=24, pady=(0, 14))

        self.msg_var = tk.StringVar(value="")
        self.msg_lbl = tk.Label(root, textvariable=self.msg_var, font=("Noto Sans", 11),
                                fg="#eff0f1", bg="#1b1e20", wraplength=370, justify="center")
        self.msg_lbl.pack(pady=(0, 12), padx=20)

        self.pbar = ttk.Progressbar(root, orient="horizontal", length=360, mode="determinate", maximum=100)
        self.pbar.pack(pady=(0, 22))

        btn_cfg = dict(font=("Noto Sans", 12, "bold"), bd=0, relief="flat", pady=12, cursor="hand2")
        self.btn_enroll = tk.Button(root, text="Перезаписать палец", bg="#3daee9", fg="#ffffff",
                                    activebackground="#2980b9", command=self.do_enroll, **btn_cfg)
        self.btn_enroll.pack(fill="x", padx=32, pady=6)

        self.btn_auth = tk.Button(root, text="Проверить палец", bg="#2ecc71", fg="#ffffff",
                                  activebackground="#27ae60", command=self.do_auth, **btn_cfg)
        self.btn_auth.pack(fill="x", padx=32, pady=6)

        self.btn_remove = tk.Button(root, text="Удалить отпечаток", bg="#da4453", fg="#ffffff",
                                    activebackground="#c0392b", command=self.do_remove, **btn_cfg)
        self.btn_remove.pack(fill="x", padx=32, pady=6)

        self.btn_cancel = tk.Button(root, text="Отмена", bg="#31363b", fg="#eff0f1",
                                    activebackground="#4d5359", command=self.do_cancel, **btn_cfg)
        self.btn_cancel.pack(fill="x", padx=32, pady=(12, 6))
        self.btn_cancel.config(state="disabled")

        self.refresh_status()

    def set_busy(self, busy):
        st = "disabled" if busy else "normal"
        self.btn_enroll.config(state=st)
        self.btn_auth.config(state=st)
        self.btn_remove.config(state=st)
        self.btn_cancel.config(state="normal" if busy else "disabled")

    def refresh_status(self):
        try:
            out = subprocess.check_output([CTL, "status"], text=True, timeout=5).strip()
        except Exception as e:
            self.status_var.set(f"Ошибка: {e}")
            self.status_lbl.config(fg="#da4453")
            return
        enrolled = "enrolled=1" in out
        daemon = "daemon=1" in out
        if not daemon:
            self.status_var.set("Служба vayu_fpd не запущена")
            self.status_lbl.config(fg="#da4453")
        elif enrolled:
            self.status_var.set("Отпечаток записан • Готов к работе")
            self.status_lbl.config(fg="#2ecc71")
        else:
            self.status_var.set("Отпечаток не записан")
            self.status_lbl.config(fg="#fdbc4b")

    def do_cancel(self):
        if self.proc and self.proc.poll() is None:
            self.proc.terminate()
        self.msg_var.set("Отменено")
        self.set_busy(False)
        self.refresh_status()

    def _run_stream(self, mode, handler):
        self.set_busy(True)
        def worker():
            try:
                self.proc = subprocess.Popen(
                    [CTL, mode],
                    stdout=subprocess.PIPE,
                    stderr=subprocess.STDOUT,
                    text=True,
                    bufsize=1,
                )
                for line in self.proc.stdout:
                    self.root.after(0, handler, line.strip())
                self.proc.wait()
            except Exception as e:
                self.root.after(0, lambda: self.msg_var.set(f"Ошибка: {e}"))
            finally:
                self.proc = None
                self.root.after(0, lambda: (self.set_busy(False), self.refresh_status()))
        threading.Thread(target=worker, daemon=True).start()

    def do_enroll(self):
        self.pbar["value"] = 0
        self.msg_var.set("Подготовка TrustZone...")
        def on_line(line):
            if line == "START":
                self.msg_var.set("Прикладывайте и убирайте палец,\nслегка меняя угол...")
            elif line.startswith("PROGRESS "):
                parts = line.split()
                if len(parts) == 3:
                    rem, total = int(parts[1]), int(parts[2])
                    done = max(0, total - rem)
                    pct = int(done * 100 / total) if total > 0 else 0
                    self.pbar["value"] = pct
                    self.msg_var.set(f"Записано {done} из {total} ({pct}%)\nОсталось касаний: {rem}")
            elif line.startswith("HINT "):
                try:
                    code = int(line.split()[1])
                    if code in HINTS:
                        self.msg_var.set(HINTS[code])
                except Exception:
                    pass
            elif line == "DONE":
                self.pbar["value"] = 100
                self.msg_var.set("Готово! Отпечаток успешно записан.")
            elif line.startswith("ERR"):
                self.msg_var.set(f"Ошибка записи: {line}")
        self._run_stream("enroll", on_line)

    def do_auth(self):
        self.pbar["value"] = 0
        self.msg_var.set("Приложите палец к сканеру (10 сек)...")
        def on_line(line):
            if line == "OK":
                self.pbar["value"] = 100
                self.msg_var.set("Совпало!")
            elif line == "NO":
                self.msg_var.set("Не совпало или время вышло.")
            elif line.startswith("ERR"):
                self.msg_var.set(f"Ошибка проверки: {line}")
        self._run_stream("auth", on_line)

    def do_remove(self):
        if not messagebox.askyesno("Удаление", "Удалить сохранённый отпечаток пальца?"):
            return
        self.pbar["value"] = 0
        try:
            subprocess.check_call([CTL, "remove"], timeout=5)
            self.msg_var.set("Отпечаток удалён.")
        except Exception as e:
            self.msg_var.set(f"Ошибка: {e}")
        self.refresh_status()

if __name__ == "__main__":
    root = tk.Tk()
    FingerprintApp(root)
    root.mainloop()
