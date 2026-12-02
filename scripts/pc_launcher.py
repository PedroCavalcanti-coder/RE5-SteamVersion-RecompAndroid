#!/usr/bin/env python3
"""Launcher de PC: o jogador dá o jogo e os mods; sai um zip pronto para o celular.

    python scripts/pc_launcher.py

A janela só chama scripts/pc_builder.py; toda a lógica (validação, limpeza segura, etapas,
pacote) fica lá, onde os testes a cobrem.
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
        self.title("RE5 Recompiled - preparar o jogo para o celular")
        self.geometry("780x640")
        self.q = queue.Queue()
        self.cancel_flag = threading.Event()
        self.worker = None
        self.game = tk.StringVar()
        self.out = tk.StringVar()
        self.keep = tk.BooleanVar(value=False)
        self.mods = []
        self.sdk = pb.find_sdk()
        self._ui()
        self.after(100, self._pump)
        self._refresh()

    def _ui(self):
        f = ttk.Frame(self, padding=10)
        f.pack(fill="both", expand=True)

        ttk.Label(f, text="1. Pasta do jogo (com re5dx9.clean.exe e a pasta nativePC_MT):").pack(anchor="w")
        r = ttk.Frame(f); r.pack(fill="x")
        ttk.Entry(r, textvariable=self.game).pack(side="left", fill="x", expand=True)
        ttk.Button(r, text="Escolher...", command=self._pick_game).pack(side="left", padx=4)
        self.game.trace_add("write", lambda *_: self._on_game())

        ttk.Label(f, text="2. Mods (opcional; pasta descompactada com nativePC_MT dentro). Se dois mods trazem o\n"
                          "    mesmo arquivo, vale o que está mais acima. No celular dá para mudar isso depois.").pack(anchor="w", pady=(10, 0))
        r = ttk.Frame(f); r.pack(fill="x")
        self.modbox = tk.Listbox(r, height=4)
        self.modbox.pack(side="left", fill="x", expand=True)
        rb = ttk.Frame(r); rb.pack(side="left", padx=4)
        ttk.Button(rb, text="Adicionar...", command=self._add_mod).pack(fill="x")
        ttk.Button(rb, text="Remover", command=self._del_mod).pack(fill="x", pady=2)
        ttk.Button(rb, text="Subir", command=lambda: self._move_mod(-1)).pack(fill="x")
        ttk.Button(rb, text="Descer", command=lambda: self._move_mod(1)).pack(fill="x", pady=2)

        ttk.Label(f, text="3. Salvar o pacote (.zip) em:").pack(anchor="w", pady=(10, 0))
        r = ttk.Frame(f); r.pack(fill="x")
        ttk.Entry(r, textvariable=self.out).pack(side="left", fill="x", expand=True)
        ttk.Button(r, text="Escolher...", command=self._pick_out).pack(side="left", padx=4)
        self.out.trace_add("write", lambda *_: self._refresh())

        self.status = tk.Text(f, height=6, wrap="word", state="disabled", background="#f4f4f4")
        self.status.pack(fill="x", pady=8)
        self.bar = ttk.Progressbar(f, maximum=1000)
        self.bar.pack(fill="x")
        self.step = ttk.Label(f, text="")
        self.step.pack(anchor="w")
        self.log = tk.Text(f, height=10, wrap="none", state="disabled")
        self.log.pack(fill="both", expand=True, pady=6)
        b = ttk.Frame(f); b.pack(fill="x")
        self.go = ttk.Button(b, text="Gerar pacote", command=self._start)
        self.go.pack(side="left")
        self.stop = ttk.Button(b, text="Cancelar", command=self.cancel_flag.set, state="disabled")
        self.stop.pack(side="left", padx=6)
        ttk.Checkbutton(b, text="Manter temporários (diagnóstico)", variable=self.keep).pack(side="left", padx=12)
        ttk.Button(b, text="Apagar temporários", command=self._clean).pack(side="right")

    # ---- entradas
    def _pick_game(self):
        d = filedialog.askdirectory(title="Pasta do jogo")
        if d:
            self.game.set(os.path.normpath(d))

    def _on_game(self):
        g = self.game.get().strip()
        if g and not self.out.get().strip():
            self.out.set(os.path.join(os.path.dirname(os.path.normpath(g)), "RE5-android.zip"))
        self._refresh()

    def _add_mod(self):
        d = filedialog.askdirectory(title="Pasta do mod")
        if not d:
            return
        d = os.path.normpath(d)
        try:
            pb.validate_mod(d)
        except pb.BuilderError as e:
            messagebox.showerror("RE5 Recompiled", str(e))
            return
        if d not in self.mods:
            self.mods.append(d)
            self.modbox.insert("end", d)
        self._refresh()

    def _del_mod(self):
        for i in reversed(self.modbox.curselection()):
            self.modbox.delete(i)
            del self.mods[i]
        self._refresh()

    def _move_mod(self, delta):
        sel = self.modbox.curselection()
        if not sel:
            return
        i = sel[0]
        j = i + delta
        if j < 0 or j >= len(self.mods):
            return
        self.mods[i], self.mods[j] = self.mods[j], self.mods[i]
        self.modbox.delete(0, "end")
        for m in self.mods:
            self.modbox.insert("end", m)
        self.modbox.selection_set(j)

    def _pick_out(self):
        f = filedialog.asksaveasfilename(title="Salvar o pacote", defaultextension=".zip",
                                         filetypes=[("Zip", "*.zip")], initialfile="RE5-android.zip")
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
        game = self.game.get().strip()
        if not game:
            return ["Escolha a pasta do jogo."], False
        try:
            info = pb.validate_game(game)
            lines.append(f"Jogo: ok ({info['build']}, SHA-256 {info['sha256'][:12]}...)")
            if info["warning"]:
                lines.append("Aviso: " + info["warning"])
        except pb.BuilderError as e:
            lines.append(f"Jogo: {e}")
            ok = False
        out = self.out.get().strip()
        if not out:
            lines.append("Escolha onde salvar o pacote.")
            ok = False
        else:
            try:
                pb.check_out_zip(out, game, self.mods)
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
        self.worker = threading.Thread(target=self._work, args=(self.game.get().strip(), out, list(self.mods)),
                                       daemon=True)
        self.worker.start()

    def _work(self, game, out, mods):
        try:
            pb.build(game, out, self.sdk, mods, keep_work=self.keep.get(),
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
        try:
            gone = pb.remove_work_dir(pb.default_work_dir(), self.game.get().strip() or None)
        except pb.BuilderError as e:
            messagebox.showerror("RE5 Recompiled", str(e))
            return
        messagebox.showinfo("RE5 Recompiled", "Temporários apagados." if gone else "Nada a apagar.")


if __name__ == "__main__":
    if len(sys.argv) > 2 and sys.argv[1] == "--script":      # exe congelado executando um script do pipeline
        sys.exit(pb.main())
    App().mainloop()
