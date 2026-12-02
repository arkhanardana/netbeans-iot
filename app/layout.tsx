import type { Metadata } from "next";
import { Plus_Jakarta_Sans, Charmonman } from "next/font/google";
import "./globals.css";

const plusJakartaSans = Plus_Jakarta_Sans({
  variable: "--font-plus-jakarta",
  subsets: ["latin"],
});

const charmonman = Charmonman({
  variable: "--font-charmonman",
  weight: ["400", "700"],
  subsets: ["latin"],
});

export const metadata: Metadata = {
  title: "Griya Waskita IOT Monitoring",
  description: "Monitor the smart home in real time",
  icons: {
    icon: "/griyawaskitalogo.png",
  },
};

export default function RootLayout({ children }: LayoutProps<"/">) {
  return (
    <html
      lang="en"
      className={`${plusJakartaSans.variable} ${charmonman.variable} h-full antialiased`}
    >
      <body className="min-h-full flex flex-col font-sans">{children}</body>
    </html>
  );
}
