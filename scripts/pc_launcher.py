#!/usr/bin/env python3
"""Launcher de PC: o jogador dá o executável do jogo; sai um zip com o código traduzido.

    python scripts/pc_launcher.py

A janela só chama scripts/pc_builder.py; toda a lógica (validação, limpeza segura, etapas,
pacote) fica lá, onde os testes a cobrem. O zip é pequeno: no celular o app o pede no card
"Jogo decompilado" e o extrai na pasta do jogo. O jogo e os mods entram pelo app, como sempre.
"""
import os
import queue
import sys
import threading
import tkinter as tk
from tkinter import filedialog, messagebox, ttk

import pc_builder as pb
import re5common as rc


class App(tk.Tk):
    def __init__(self):
        super().__init__()
        self.title("RE5 Recompiled - decompilar o jogo para o celular")
        self.geometry("780x560")
        self.q = queue.Queue()
        self.cancel_flag = threading.Event()
        self.worker = None
        self.exe = tk.StringVar()
        self.out = tk.StringVar()
        self.keep = tk.BooleanVar(value=False)
        self.sdk = pb.find_sdk()
        self._ui()
        self.after(100, self._pump)
        self._refresh()

    def _ui(self):
        f = ttk.Frame(self, padding=10)
        f.pack(fill="both", expand=True)

        ttk.Label(f, text="1. Executável do jogo sem proteção (re5dx9.clean.exe) ou a pasta que o tem:").pack(anchor="w")
        r = ttk.Frame(f); r.pack(fill="x")
        ttk.Entry(r, textvariable=self.exe).pack(side="left", fill="x", expand=True)
        ttk.Button(r, text="Arquivo...", command=self._pick_exe).pack(side="left", padx=4)
        ttk.Button(r, text="Pasta...", command=self._pick_dir).pack(side="left")
        self.exe.trace_add("write", lambda *_: self._on_exe())

        ttk.Label(f, text="2. Salvar o zip do jogo decompilado em:").pack(anchor="w", pady=(10, 0))
        r = ttk.Frame(f); r.pack(fill="x")
        ttk.Entry(r, textvariable=self.out).pack(side="left", fill="x", expand=True)
        ttk.Button(r, text="Escolher...", command=self._pick_out).pack(side="left", padx=4)
        self.out.trace_add("write", lambda *_: self._refresh())

        ttk.Label(f, text="3. Copie o zip para o celular. No app, use \"Jogo decompilado\" e escolha o arquivo.\n"
                          "    O jogo e os mods continuam sendo importados pelo app, como antes.").pack(anchor="w", pady=(10, 0))

        self.status = tk.Text(f, height=6, wrap="word", state="disabled", background="#f4f4f4")
        self.status.pack(fill="x", pady=8)
        self.bar = ttk.Progressbar(f, maximum=1000)
        self.bar.pack(fill="x")
        self.step = ttk.Label(f, text="")
        self.step.pack(anchor="w")
        self.log = tk.Text(f, height=10, wrap="none", state="disabled")
        self.log.pack(fill="both", expand=True, pady=6)
        b = ttk.Frame(f); b.pack(fill="x")
        self.go = ttk.Button(b, text="Decompilar o jogo", command=self._start)
        self.go.pack(side="left")
        self.stop = ttk.Button(b, text="Cancelar", command=self.cancel_flag.set, state="disabled")
        self.stop.pack(side="left", padx=6)
        ttk.Checkbutton(b, text="Manter temporários (diagnóstico)", variable=self.keep).pack(side="left", padx=12)
        ttk.Button(b, text="Apagar temporários", command=self._clean).pack(side="right")

    # ---- entradas
    def _pick_exe(self):
        p = filedialog.askopenfilename(title="Executável do jogo", filetypes=[("Executável", "*.exe"), ("Todos", "*.*")])
        if p:
            self.exe.set(os.path.normpath(p))

    def _pick_dir(self):
        d = filedialog.askdirectory(title="Pasta que tem o re5dx9.clean.exe")
        if d:
            self.exe.set(os.path.normpath(d))

    def _on_exe(self):
        e = self.exe.get().strip()
        if e and not self.out.get().strip():
            fixed = pb.default_output_zip()          # sob o RecompLauncher: {data}/output
            if fixed:
                os.makedirs(os.path.dirname(fixed), exist_ok=True)
                self.out.set(fixed)
            else:
                base = e if os.path.isdir(e) else os.path.dirname(e)
                self.out.set(os.path.join(os.path.dirname(os.path.normpath(base)) or base, "RE5-jogo-decompilado.zip"))
        self._refresh()

    def _pick_out(self):
        f = filedialog.asksaveasfilename(title="Salvar o zip do jogo decompilado", defaultextension=".zip",
                                         filetypes=[("Zip", "*.zip")], initialfile="RE5-jogo-decompilado.zip")
        if f:
            self.out.set(os.path.normpath(f))

    # ---- estado
    def _say(self, widget, text, replace=False):
        widget.configure(state="normal")
        if replace:
            widget.delete("1.0", "end")
        widget.insert("end", text)
        widget.see("end")
        widget.configure(state="disabled")

    def _problems(self):
        """(linhas de status, pode_gerar)"""
        lines, ok = [], True
        exe = self.exe.get().strip()
        if not exe:
            return ["Escolha o executável do jogo."], False
        try:
            info = pb.validate_exe(exe)
            lines.append(f"Executável: ok ({info['build']}, SHA-256 {info['sha256'][:12]}...)")
            if info["warning"]:
                lines.append("Aviso: " + info["warning"])
        except pb.BuilderError as e:
            lines.append(f"Executável: {e}")
            ok = False
        out = self.out.get().strip()
        if not out:
            lines.append("Escolha onde salvar o zip.")
            ok = False
        else:
            try:
                pb.check_out_zip(out, exe)
            except pb.BuilderError as e:
                lines.append(str(e))
                ok = False
        if not self.sdk:
            lines.append("Falta o SDK (pasta sdk ao lado do programa).")
            ok = False
        else:
            for n, good, d in pb.check_sdk(self.sdk):
                if not good:
                    lines.append(f"Falta {n}: {d}")
                    ok = False
        return lines, ok

    def _refresh(self):
        lines, _ok = self._problems()
        self._say(self.status, "\n".join(lines), replace=True)

    # ---- execução
    def _start(self):
        lines, ok = self._problems()
        if not ok:
            messagebox.showerror("RE5 Recompiled", "\n".join(lines))
            return
        out = self.out.get().strip()
        if os.path.exists(out) and not messagebox.askyesno("RE5 Recompiled", f"{out} já existe. Substituir?"):
            return
        self.cancel_flag.clear()
        self.go.configure(state="disabled")
        self.stop.configure(state="normal")
        self._say(self.log, "", replace=True)
        self.worker = threading.Thread(target=self._work, args=(self.exe.get().strip(), out), daemon=True)
        self.worker.start()

    def _work(self, exe, out):
        try:
            pb.build(exe, out, self.sdk, keep_work=self.keep.get(),
                     log=lambda s: self.q.put(("log", s)),
                     progress=lambda step, frac: self.q.put(("prog", (step, frac))),
                     cancel=self.cancel_flag.is_set)
            self.q.put(("done", f"Pronto! Copie para o celular:\n{out}"))
        except pb.BuilderError as e:
            self.q.put(("fail", str(e)))
        except Exception as e:  # erro de programação: mostra, não esconde
            self.q.put(("fail", f"erro inesperado: {e!r}"))

    def _pump(self):
        try:
            while True:
                kind, v = self.q.get_nowait()
                if kind == "log":
                    self._say(self.log, v + "\n")
                elif kind == "prog":
                    step, frac = v
                    i = pb.STEPS.index(step) if step in pb.STEPS else 0
                    self.bar["value"] = 1000 * (i + frac) / len(pb.STEPS)
                    self.step.configure(text=f"Etapa: {step}")
                else:
                    self.go.configure(state="normal")
                    self.stop.configure(state="disabled")
                    if kind == "done":
                        self.bar["value"] = 1000
                    (messagebox.showinfo if kind == "done" else messagebox.showerror)("RE5 Recompiled", v)
        except queue.Empty:
            pass
        self.after(100, self._pump)

    def _clean(self):
        if self.worker and self.worker.is_alive():
            messagebox.showinfo("RE5 Recompiled", "Espere terminar ou cancele.")
            return
        e = self.exe.get().strip()
        protect = (e if os.path.isdir(e) else os.path.dirname(e)) if e else None
        try:
            gone = pb.remove_work_dir(pb.default_work_dir(), protect or None)
            gone = pb.remove_cache() or gone      # o catálogo guardado para a próxima geração
        except pb.BuilderError as err:
            messagebox.showerror("RE5 Recompiled", str(err))
            return
        messagebox.showinfo("RE5 Recompiled", "Temporários apagados." if gone else "Nada a apagar.")


if __name__ == "__main__":
    if len(sys.argv) > 2 and sys.argv[1] == "--script":      # exe congelado executando um script do pipeline
        sys.exit(pb.main())
    app = App()
    g = pb.game_arg(sys.argv[1:])      # --game <exe ou pasta>: o RecompLauncher (ou um atalho) já passa o executável
    if g:
        app.exe.set(os.path.normpath(g))
    app.mainloop()
