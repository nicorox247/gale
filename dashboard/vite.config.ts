import react from '@vitejs/plugin-react'
import { defineConfig } from 'vite'

// The live receiver only accepts browser requests from the Vercel site (CORS),
// so in `npm run dev` the page asks this dev server at /api and it forwards
// the request to Render. Use with VITE_API_BASE=/api (see .env.example).
// Dev only: the production build calls the receiver directly.
const RECEIVER_URL = process.env.RECEIVER_URL ?? 'https://wx-receiver-f93z.onrender.com'

// https://vite.dev/config/
export default defineConfig({
  plugins: [react()],
  server: {
    proxy: {
      '/api': {
        target: RECEIVER_URL,
        changeOrigin: true,
        rewrite: (path) => path.replace(/^\/api/, ''),
      },
    },
  },
})
