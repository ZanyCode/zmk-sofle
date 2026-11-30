import { defineConfig } from "vite";
import { svelte } from "@sveltejs/vite-plugin-svelte";

// The app loads the built files from a virtual host (see SofleManager/MainWindow.xaml.cs), so
// asset paths are relative. In development the window loads the dev server on port 5173.
export default defineConfig({
  plugins: [svelte()],
  base: "./",
  // The mock host reads config/eyelash_sofle.keymap (Export in the browser).
  server: { port: 5173, strictPort: true, fs: { allow: [".", "../../config"] } },
  build: { outDir: "dist", emptyOutDir: true },
});
